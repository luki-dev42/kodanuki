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

static std::vector<VkDescriptorType> passBindings() {
	std::vector<VkDescriptorType> types(passBindingCount, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	for (const std::uint32_t image : { hitsBinding, visibilityBinding, specularBinding, shownBinding, litBinding, historyOutBinding, placedBinding, shadesBinding, shadesOutBinding, smoothedBinding, smoothedOtherBinding }) {
		types[image] = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	}
	types[historyBinding] = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	return types;
}

static ComputePipeline passPipeline(const Device& device, std::span<const std::uint32_t> words) {
	const PipelineInput input = {
		.words     = words,
		.bindings  = passBindings(),
		.pushBytes = sizeof(CameraBlock),
	};
	return createdComputePipeline(device, input);
}

static std::vector<ComputePipeline> passPipelines(const Device& device, const PassMaking& making) {
	std::vector<ComputePipeline> pipelines;
	for (std::uint32_t turn = 0; making.runs && turn < making.turns; ++turn) {
		pipelines.push_back(passPipeline(device, making.words));
	}
	return pipelines;
}

static Pass madePass(const Device& device, const PassMaking& making) {
	return Pass {
		.name      = making.name,
		.pipelines = passPipelines(device, making),
		.scale     = making.scale,
		.side      = making.side,
		.flags     = making.flags,
		.runs      = making.runs,
	};
}

static PassMaking denoiseMaking(const PassSetup& setup, std::uint32_t round) {
	return PassMaking {
		.name  = "denoise" + std::to_string(round + 1),
		.words = denoiseWords(),
		.scale = PassScale::Full,
		.side  = workgroupSide,
		.flags = litFlag | (round << denoiseShift),
		.turns = 2,
		.runs  = setup.options.shadows && setup.options.upscale,
	};
}

static_assert(denoiseRounds == 3, "the passes hold 3 denoise rounds");

static std::vector<PassMaking> passMakings(const PassSetup& setup) {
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
			.scale = PassScale::Lamped,
			.side  = workgroupSide,
			.flags = setup.options.upscale ? litFlag : 0,
			.turns = 2,
			.runs  = setup.options.shadows,
		},
		PassMaking {
			.name  = "specular",
			.words = specularWords(),
			.scale = PassScale::Full,
			.side  = workgroupSide,
			.flags = 0,
			.turns = 1,
			.runs  = setup.options.specular,
		},
		PassMaking {
			.name  = "shades",
			.words = shadesWords(),
			.scale = PassScale::Full,
			.side  = workgroupSide,
			.flags = litFlag,
			.turns = 2,
			.runs  = setup.options.shadows && setup.options.upscale,
		},
		denoiseMaking(setup, 0),
		denoiseMaking(setup, 1),
		denoiseMaking(setup, 2),
		PassMaking {
			.name  = "light",
			.words = setup.lightWords,
			.scale = PassScale::Full,
			.side  = workgroupSide,
			.flags = setup.options.upscale ? litFlag : 0,
			.turns = 2,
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

static StorageImage frameImage(const Device& device, VkExtent2D size, VkFormat format) {
	const ImageShape shape = {
		.width  = size.width,
		.height = size.height,
		.format = format,
	};
	return createdStorageImage(device, shape);
}

static FrameImages createdFrameImages(const Device& device, const PassSetup& setup) {
	const bool upscale     = setup.options.upscale;
	const VkExtent2D drawn = drawnSize(setup.size, upscale);
	const VkExtent2D pixel = { 1, 1 };
	const VkExtent2D lit   = upscale ? drawn : pixel;
	const VkExtent2D held  = upscale ? setup.size : pixel;
	const VkExtent2D shade = { lit.width, lit.height * (upscale ? shadeLayers : 1) };
	return FrameImages {
		.hits       = frameImage(device, drawn, VK_FORMAT_R32G32B32A32_SFLOAT),
		.placed     = frameImage(device, drawn, VK_FORMAT_R32_UINT),
		.visibility = frameImage(device, drawn, VK_FORMAT_R16G16B16A16_SFLOAT),
		.specular   = frameImage(device, drawn, VK_FORMAT_R16G16B16A16_SFLOAT),
		.lit        = frameImage(device, lit, VK_FORMAT_R16G16B16A16_SFLOAT),
		.history    = { frameImage(device, held, VK_FORMAT_R16G16B16A16_SFLOAT), frameImage(device, held, VK_FORMAT_R16G16B16A16_SFLOAT) },
		.shades     = { frameImage(device, shade, VK_FORMAT_R16G16B16A16_SFLOAT), frameImage(device, shade, VK_FORMAT_R16G16B16A16_SFLOAT) },
		.smoothed   = { frameImage(device, shade, VK_FORMAT_R16G16B16A16_SFLOAT), frameImage(device, shade, VK_FORMAT_R16G16B16A16_SFLOAT) },
		.sampler    = createdBilinearSampler(device),
		.shown      = frameImage(device, setup.size, VK_FORMAT_R8G8B8A8_UNORM),
	};
}

static ImageBinding imageBinding(std::uint32_t binding, const StorageImage& image) {
	return ImageBinding {
		.binding = binding,
		.view    = image.view,
	};
}

static std::vector<ImageBinding> turnStorageImages(const FrameImages& images, std::size_t turn) {
	return {
		imageBinding(hitsBinding, images.hits),
		imageBinding(placedBinding, images.placed),
		imageBinding(visibilityBinding, images.visibility),
		imageBinding(specularBinding, images.specular),
		imageBinding(shownBinding, images.shown),
		imageBinding(litBinding, images.lit),
		imageBinding(historyOutBinding, images.history[turn]),
		imageBinding(shadesOutBinding, images.shades[turn]),
		imageBinding(shadesBinding, images.shades[1 - turn]),
		imageBinding(smoothedBinding, images.smoothed[0]),
		imageBinding(smoothedOtherBinding, images.smoothed[1]),
	};
}

static SampledBinding turnHistory(const FrameImages& images, std::size_t turn) {
	return SampledBinding {
		.binding = historyBinding,
		.view    = images.history[1 - turn].view,
		.sampler = images.sampler,
	};
}

static void bindImages(const Device& device, const Pass& pass, const FrameImages& images) {
	for (std::size_t turn = 0; turn < pass.pipelines.size(); ++turn) {
		for (const ImageBinding& binding : turnStorageImages(images, turn)) {
			bindStorageImage(device, pass.pipelines[turn], binding);
		}
		bindSampledImage(device, pass.pipelines[turn], turnHistory(images, turn));
	}
}

static void checkedPushRoom(const Device& device) {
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

static void destroyFrameImages(const Device& device, const FrameImages& images) {
	for (const StorageImage& image : { images.shown, images.smoothed[1], images.smoothed[0], images.shades[1], images.shades[0], images.history[1], images.history[0], images.lit, images.specular, images.visibility, images.placed, images.hits }) {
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

static BufferBinding arrayBinding(std::uint32_t binding, const ImportedArray& array) {
	return BufferBinding {
		.binding = binding,
		.buffer  = array.buffer,
		.offset  = array.offset,
		.range   = array.range,
	};
}

static BufferBinding wholeBinding(std::uint32_t binding, const Buffer& buffer) {
	return BufferBinding {
		.binding = binding,
		.buffer  = buffer.buffer,
		.offset  = 0,
		.range   = VK_WHOLE_SIZE,
	};
}

static std::vector<BufferBinding> bufferBindings(const PassBuffers& buffers) {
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
		wholeBinding(placementsBinding, buffers.tree.placements),
		wholeBinding(asksBinding, buffers.tree.asks),
		wholeBinding(askedBinding, buffers.tree.asked),
		arrayBinding(nodeBytesBinding, arrays.nodes),
		wholeBinding(frameBinding, buffers.tree.frame),
		wholeBinding(topsBinding, buffers.tree.tops),
		wholeBinding(slotLastBinding, buffers.tree.slotLast),
		wholeBinding(materialsBinding, buffers.looks.materials),
		wholeBinding(stopsBinding, buffers.looks.stops),
		wholeBinding(skyBinding, buffers.looks.sky),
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
	for (ComputePipeline& pipeline : light.pipelines) {
		destroyComputePipeline(device, pipeline);
		pipeline = passPipeline(device, words);
	}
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

std::uint32_t frameFlags(const ViewerOptions& options) {
	const std::uint32_t shadows  = options.shadows ? shadowsFlag : 0;
	const std::uint32_t specular = options.specular ? specularFlag : 0;
	return shadows | specular;
}

static VkExtent2D dispatchedSize(const CameraBlock& camera, const PassFrame& frame, const Pass& pass) {
	const std::uint32_t row = pass.side * std::max(frame.lamps, 1u);
	switch (pass.scale) {
		case PassScale::Shown:
			return { camera.shownWidth, camera.shownHeight };
		case PassScale::Lamped:
			return { (camera.width + row - 1) / row * row, camera.height };
		case PassScale::Full:
			break;
	}
	return { camera.width, camera.height };
}

static Access shaderReadsAndWrites() {
	return Access {
		.stages   = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		.accesses = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
	};
}

static void recordAskedCleared(VkCommandBuffer commands, const TreeBuffers& buffers) {
	const Access cleared = {
		.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
		.accesses = VK_ACCESS_TRANSFER_WRITE_BIT,
	};
	vkCmdFillBuffer(commands, buffers.asked.buffer, 0, VK_WHOLE_SIZE, 0);
	recordBarrier(commands, cleared, shaderReadsAndWrites());
}

static void recordPass(VkCommandBuffer commands, const PassFrame& frame, const Pass& pass) {
	const ComputePipeline& pipeline = pass.pipelines[(frame.drawn - 1) % pass.pipelines.size()];
	CameraBlock camera              = frame.camera;
	camera.flags |= pass.flags;
	recordPipeline(commands, pipeline);
	vkCmdPushConstants(commands, pipeline.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CameraBlock), &camera);
	recordDispatch(commands, dispatchedSize(camera, frame, pass), pass.side);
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
