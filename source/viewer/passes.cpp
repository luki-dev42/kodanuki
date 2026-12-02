#include "viewer/passes.h"
#include "viewer/upscale.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ranges>

namespace kodanuki::viewer {

struct PassMaking {
	std::string name;
	std::span<const std::uint32_t> words;
	PassScale scale;
	std::uint32_t side;
	std::uint32_t flags;
	std::uint32_t turns;
	bool runs;
};

static_assert(sizeof(CameraBlock) == 160, "the passes push the camera block as 160 bytes");

constexpr std::uint32_t upscaleSide = 16;

std::vector<VkDescriptorType> passBindings() {
	std::vector<VkDescriptorType> types(passBindingCount, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	for (const std::uint32_t image : { hitsBinding, visibilityBinding, specularBinding, shownBinding, litBinding, historyOutBinding }) {
		types[image] = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	}
	types[historyBinding] = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	return types;
}

ComputePipeline passPipeline(const Device& device, std::span<const std::uint32_t> words) {
	const PipelineInput input = {
		.words     = words,
		.bindings  = passBindings(),
		.pushBytes = sizeof(CameraBlock),
	};
	return createdComputePipeline(device, input);
}

std::vector<ComputePipeline> passPipelines(const Device& device, const PassMaking& making) {
	std::vector<ComputePipeline> pipelines;
	for (std::uint32_t turn = 0; making.runs && turn < making.turns; ++turn) {
		pipelines.push_back(passPipeline(device, making.words));
	}
	return pipelines;
}

Pass madePass(const Device& device, const PassMaking& making) {
	return Pass {
		.name      = making.name,
		.pipelines = passPipelines(device, making),
		.scale     = making.scale,
		.side      = making.side,
		.flags     = making.flags,
		.runs      = making.runs,
	};
}

std::vector<PassMaking> passMakings(const PassSetup& setup) {
	const PassScale traced = setup.options.shadowHalf ? PassScale::Half : PassScale::Full;
	return {
		PassMaking {
			.name  = "march",
			.words = marchWords(),
			.scale = PassScale::Full,
			.side  = workgroupSide,
			.flags = 0,
			.turns = 1,
			.runs  = true,
		},
		PassMaking {
			.name  = "shadow",
			.words = shadowWords(),
			.scale = traced,
			.side  = workgroupSide,
			.flags = 0,
			.turns = 1,
			.runs  = setup.options.shadows,
		},
		PassMaking {
			.name  = "specular",
			.words = specularWords(),
			.scale = traced,
			.side  = workgroupSide,
			.flags = 0,
			.turns = 1,
			.runs  = setup.options.specular,
		},
		PassMaking {
			.name  = "light",
			.words = setup.lightWords,
			.scale = PassScale::Full,
			.side  = workgroupSide,
			.flags = setup.options.upscale ? litFlag : 0,
			.turns = 1,
			.runs  = true,
		},
		PassMaking {
			.name  = "upscale",
			.words = upscaleWords(),
			.scale = PassScale::Shown,
			.side  = upscaleSide,
			.flags = 0,
			.turns = 2,
			.runs  = setup.options.upscale,
		},
	};
}

StorageImage frameImage(const Device& device, VkExtent2D size, VkFormat format) {
	const ImageShape shape = {
		.width  = size.width,
		.height = size.height,
		.format = format,
	};
	return createdStorageImage(device, shape);
}

FrameImages createdFrameImages(const Device& device, const PassSetup& setup) {
	const bool upscale     = setup.options.upscale;
	const VkExtent2D drawn = drawnSize(setup.size, upscale);
	const VkExtent2D pixel = { 1, 1 };
	const VkExtent2D lit   = upscale ? drawn : pixel;
	const VkExtent2D held  = upscale ? setup.size : pixel;
	return FrameImages {
		.hits       = frameImage(device, drawn, VK_FORMAT_R32G32B32A32_SFLOAT),
		.visibility = frameImage(device, drawn, VK_FORMAT_R16_SFLOAT),
		.specular   = frameImage(device, drawn, VK_FORMAT_R16G16B16A16_SFLOAT),
		.lit        = frameImage(device, lit, VK_FORMAT_R16G16B16A16_SFLOAT),
		.history    = { frameImage(device, held, VK_FORMAT_R16G16B16A16_SFLOAT), frameImage(device, held, VK_FORMAT_R16G16B16A16_SFLOAT) },
		.sampler    = createdBilinearSampler(device),
		.shown      = frameImage(device, setup.size, VK_FORMAT_R8G8B8A8_UNORM),
	};
}

ImageBinding imageBinding(std::uint32_t binding, const StorageImage& image) {
	return ImageBinding {
		.binding = binding,
		.view    = image.view,
	};
}

std::vector<ImageBinding> turnStorageImages(const FrameImages& images, std::size_t turn) {
	return {
		imageBinding(hitsBinding, images.hits),
		imageBinding(visibilityBinding, images.visibility),
		imageBinding(specularBinding, images.specular),
		imageBinding(shownBinding, images.shown),
		imageBinding(litBinding, images.lit),
		imageBinding(historyOutBinding, images.history[turn]),
	};
}

SampledBinding turnHistory(const FrameImages& images, std::size_t turn) {
	return SampledBinding {
		.binding = historyBinding,
		.view    = images.history[1 - turn].view,
		.sampler = images.sampler,
	};
}

void bindImages(const Device& device, const Pass& pass, const FrameImages& images) {
	for (std::size_t turn = 0; turn < pass.pipelines.size(); ++turn) {
		for (const ImageBinding& binding : turnStorageImages(images, turn)) {
			bindStorageImage(device, pass.pipelines[turn], binding);
		}
		bindSampledImage(device, pass.pipelines[turn], turnHistory(images, turn));
	}
}

void checkedPushRoom(const Device& device) {
	const std::uint32_t room = device.properties.limits.maxPushConstantsSize;
	if (room >= sizeof(CameraBlock)) {
		return;
	}
	std::fprintf(stderr, "kodanuki_view: the GPU's push constants hold %u bytes, the passes push %zu\n", room, sizeof(CameraBlock));
	std::exit(1);
}

ScenePasses createdScenePasses(const Device& device, const PassSetup& setup) {
	checkedPushRoom(device);
	ScenePasses made = {
		.images    = createdFrameImages(device, setup),
		.passes    = {},
		.drawnSize = drawnSize(setup.size, setup.options.upscale),
	};
	for (const PassMaking& making : passMakings(setup)) {
		made.passes.push_back(madePass(device, making));
	}
	for (const Pass& pass : made.passes | std::views::filter(&Pass::runs)) {
		bindImages(device, pass, made.images);
	}
	return made;
}

void destroyFrameImages(const Device& device, const FrameImages& images) {
	for (const StorageImage& image : { images.shown, images.history[1], images.history[0], images.lit, images.specular, images.visibility, images.hits }) {
		destroyStorageImage(device, image);
	}
	vkDestroySampler(device.logical, images.sampler, nullptr);
}

void destroyScenePasses(const Device& device, const ScenePasses& passes) {
	for (const Pass& pass : passes.passes) {
		for (const ComputePipeline& pipeline : pass.pipelines) {
			destroyComputePipeline(device, pipeline);
		}
	}
	destroyFrameImages(device, passes.images);
}

ScenePasses resizedPasses(const Device& device, const ScenePasses& passes, const PassSetup& setup) {
	destroyFrameImages(device, passes.images);
	ScenePasses changed = passes;
	changed.images      = createdFrameImages(device, setup);
	changed.drawnSize   = drawnSize(setup.size, setup.options.upscale);
	for (const Pass& pass : changed.passes | std::views::filter(&Pass::runs)) {
		bindImages(device, pass, changed.images);
	}
	return changed;
}

BufferBinding arrayBinding(std::uint32_t binding, const ImportedArray& array) {
	return BufferBinding {
		.binding = binding,
		.buffer  = array.buffer,
		.offset  = array.offset,
		.range   = array.range,
	};
}

BufferBinding wholeBinding(std::uint32_t binding, const Buffer& buffer) {
	return BufferBinding {
		.binding = binding,
		.buffer  = buffer.buffer,
		.offset  = 0,
		.range   = VK_WHOLE_SIZE,
	};
}

std::vector<BufferBinding> bufferBindings(const PassBuffers& buffers) {
	const TreeArrays& arrays = buffers.tree.arrays;
	return {
		arrayBinding(nodesBinding, arrays.nodes),
		arrayBinding(surfacesBinding, arrays.surfaces),
		arrayBinding(solidsBinding, arrays.solids),
		arrayBinding(runsBinding, arrays.runs),
		arrayBinding(listsBinding, arrays.lists),
		arrayBinding(referencesBinding, arrays.references),
		arrayBinding(cutsBinding, arrays.cuts),
		arrayBinding(slotsBinding, arrays.slots),
		wholeBinding(sceneLeavesBinding, buffers.tree.sceneLeaves),
		wholeBinding(tileLeavesBinding, buffers.tree.tileLeaves),
		wholeBinding(asksBinding, buffers.tree.asks),
		wholeBinding(askedBinding, buffers.tree.asked),
		arrayBinding(nodeBytesBinding, arrays.nodes),
		wholeBinding(frameBinding, buffers.tree.frame),
		wholeBinding(topsBinding, buffers.tree.tops),
		wholeBinding(slotLastBinding, buffers.tree.slotLast),
		wholeBinding(materialsBinding, buffers.looks.materials),
		wholeBinding(stopsBinding, buffers.looks.stops),
	};
}

void bindPassBuffers(const Device& device, const ScenePasses& passes, const PassBuffers& buffers) {
	const std::vector<BufferBinding> bindings = bufferBindings(buffers);
	for (const Pass& pass : passes.passes) {
		for (const ComputePipeline& pipeline : pass.pipelines) {
			for (const BufferBinding& binding : bindings) {
				bindStorageBuffer(device, pipeline, binding);
			}
		}
	}
}

ScenePasses withLightWords(const Device& device, const ScenePasses& passes, std::span<const std::uint32_t> words) {
	ScenePasses changed = passes;
	Pass& light         = *std::ranges::find(changed.passes, std::string("light"), &Pass::name);
	destroyComputePipeline(device, light.pipelines[0]);
	light.pipelines[0] = passPipeline(device, words);
	bindImages(device, light, changed.images);
	return changed;
}

std::vector<std::string> runningPassNames(const ScenePasses& passes) {
	std::vector<std::string> names;
	for (const Pass& pass : passes.passes | std::views::filter(&Pass::runs)) {
		names.push_back(pass.name);
	}
	return names;
}

std::uint32_t frameFlags(const ViewerOptions& options, std::uint32_t drawn) {
	const std::uint32_t shadows  = options.shadows ? shadowsFlag : 0;
	const std::uint32_t specular = options.specular ? specularFlag : 0;
	const std::uint32_t half     = options.shadowHalf ? halfFlag : 0;
	return shadows | specular | half | ((drawn & 3u) << turnShift);
}

VkExtent2D dispatchedSize(const CameraBlock& camera, PassScale scale) {
	switch (scale) {
		case PassScale::Half:
			return { (camera.width + 1) / 2, (camera.height + 1) / 2 };
		case PassScale::Shown:
			return { camera.shownWidth, camera.shownHeight };
		case PassScale::Full:
			break;
	}
	return { camera.width, camera.height };
}

Access shaderReadsAndWrites() {
	return Access {
		.stages   = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		.accesses = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
	};
}

void recordAskedCleared(VkCommandBuffer commands, const TreeBuffers& buffers) {
	const Access cleared = {
		.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
		.accesses = VK_ACCESS_TRANSFER_WRITE_BIT,
	};
	vkCmdFillBuffer(commands, buffers.asked.buffer, 0, VK_WHOLE_SIZE, 0);
	recordBarrier(commands, cleared, shaderReadsAndWrites());
}

void recordPass(VkCommandBuffer commands, const PassFrame& frame, const Pass& pass) {
	const ComputePipeline& pipeline = pass.pipelines[(frame.drawn - 1) % pass.pipelines.size()];
	CameraBlock camera              = frame.camera;
	camera.flags |= pass.flags;
	recordPipeline(commands, pipeline);
	vkCmdPushConstants(commands, pipeline.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CameraBlock), &camera);
	recordDispatch(commands, dispatchedSize(camera, pass.scale), pass.side);
}

void recordPasses(VkCommandBuffer commands, const PassFrame& frame, const Timing& timing) {
	const Access hostReads = {
		.stages   = VK_PIPELINE_STAGE_HOST_BIT,
		.accesses = VK_ACCESS_HOST_READ_BIT,
	};
	recordTimingReset(commands, timing);
	recordAskedCleared(commands, frame.buffers);
	std::uint32_t slot = 0;
	for (const Pass& pass : frame.passes.passes | std::views::filter(&Pass::runs)) {
		recordPassStart(commands, timing, slot);
		recordPass(commands, frame, pass);
		recordPassEnd(commands, timing, slot);
		recordBarrier(commands, shaderWrites(), shaderReadsAndWrites());
		slot += 1;
	}
	recordBarrier(commands, shaderWrites(), hostReads);
}

}
