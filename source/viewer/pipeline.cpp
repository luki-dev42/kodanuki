#include "viewer/pipeline.h"

namespace kodanuki::viewer {

const std::uint32_t presentShader[] = {
#include "present.spv.inc"
};

const std::uint32_t testPatternShader[] = {
#include "test_pattern.spv.inc"
};

const std::uint32_t marchShader[] = {
#include "march.spv.inc"
};

const std::uint32_t shadowShader[] = {
#include "shadow.spv.inc"
};

const std::uint32_t shadesShader[] = {
#include "shades.spv.inc"
};

const std::uint32_t denoiseShader[] = {
#include "denoise.spv.inc"
};

const std::uint32_t specularShader[] = {
#include "specular.spv.inc"
};

const std::uint32_t upscaleShader[] = {
#include "upscale.spv.inc"
};

const std::uint32_t flatLightShader[] = {
#include "flat_light.spv.inc"
};

static std::vector<VkDescriptorSetLayoutBinding> layoutBindings(const std::vector<VkDescriptorType>& types) {
	std::vector<VkDescriptorSetLayoutBinding> bindings;
	for (std::uint32_t binding = 0; binding < types.size(); ++binding) {
		const VkDescriptorSetLayoutBinding described = {
			.binding            = binding,
			.descriptorType     = types[binding],
			.descriptorCount    = 1,
			.stageFlags         = VK_SHADER_STAGE_COMPUTE_BIT,
			.pImmutableSamplers = nullptr,
		};
		bindings.push_back(described);
	}
	return bindings;
}

static VkDescriptorSetLayout createdSetLayout(const Device& device, const std::vector<VkDescriptorType>& types) {
	const std::vector<VkDescriptorSetLayoutBinding> bindings = layoutBindings(types);
	const VkDescriptorSetLayoutCreateInfo info               = {
		.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.pNext        = nullptr,
		.flags        = 0,
		.bindingCount = std::uint32_t(bindings.size()),
		.pBindings    = bindings.data(),
	};
	VkDescriptorSetLayout layout = VK_NULL_HANDLE;
	checkedVulkan(vkCreateDescriptorSetLayout(device.logical, &info, nullptr, &layout), "vkCreateDescriptorSetLayout");
	return layout;
}

static VkPipelineLayout createdPipelineLayout(const Device& device, VkDescriptorSetLayout setLayout, std::uint32_t pushBytes) {
	const VkPushConstantRange push = {
		.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
		.offset     = 0,
		.size       = pushBytes,
	};
	const VkPipelineLayoutCreateInfo info = {
		.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.pNext                  = nullptr,
		.flags                  = 0,
		.setLayoutCount         = 1,
		.pSetLayouts            = &setLayout,
		.pushConstantRangeCount = pushBytes != 0 ? 1u : 0u,
		.pPushConstantRanges    = &push,
	};
	VkPipelineLayout layout = VK_NULL_HANDLE;
	checkedVulkan(vkCreatePipelineLayout(device.logical, &info, nullptr, &layout), "vkCreatePipelineLayout");
	return layout;
}

static VkShaderModule createdShaderModule(const Device& device, std::span<const std::uint32_t> words) {
	const VkShaderModuleCreateInfo info = {
		.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.pNext    = nullptr,
		.flags    = 0,
		.codeSize = words.size_bytes(),
		.pCode    = words.data(),
	};
	VkShaderModule module = VK_NULL_HANDLE;
	checkedVulkan(vkCreateShaderModule(device.logical, &info, nullptr, &module), "vkCreateShaderModule");
	return module;
}

static VkPipeline createdPipeline(const Device& device, std::span<const std::uint32_t> words, VkPipelineLayout layout) {
	const VkShaderModule module            = createdShaderModule(device, words);
	const VkComputePipelineCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.stage = {
			.sType               = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.pNext               = nullptr,
			.flags               = 0,
			.stage               = VK_SHADER_STAGE_COMPUTE_BIT,
			.module              = module,
			.pName               = "main",
			.pSpecializationInfo = nullptr,
		},
		.layout             = layout,
		.basePipelineHandle = VK_NULL_HANDLE,
		.basePipelineIndex  = -1,
	};
	VkPipeline pipeline   = VK_NULL_HANDLE;
	const VkResult result = vkCreateComputePipelines(device.logical, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
	vkDestroyShaderModule(device.logical, module, nullptr);
	checkedVulkan(result, "vkCreateComputePipelines");
	return pipeline;
}

static std::vector<VkDescriptorPoolSize> poolSizes(const std::vector<VkDescriptorType>& types) {
	std::vector<VkDescriptorPoolSize> sizes;
	for (const VkDescriptorType type : types) {
		const VkDescriptorPoolSize size = {
			.type            = type,
			.descriptorCount = 1,
		};
		sizes.push_back(size);
	}
	return sizes;
}

static VkDescriptorPool createdDescriptorPool(const Device& device, const std::vector<VkDescriptorType>& types) {
	const std::vector<VkDescriptorPoolSize> sizes = poolSizes(types);
	const VkDescriptorPoolCreateInfo info         = {
		.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.pNext         = nullptr,
		.flags         = 0,
		.maxSets       = 1,
		.poolSizeCount = std::uint32_t(sizes.size()),
		.pPoolSizes    = sizes.data(),
	};
	VkDescriptorPool pool = VK_NULL_HANDLE;
	checkedVulkan(vkCreateDescriptorPool(device.logical, &info, nullptr, &pool), "vkCreateDescriptorPool");
	return pool;
}

static VkDescriptorSet allocatedSet(const Device& device, VkDescriptorPool pool, VkDescriptorSetLayout setLayout) {
	const VkDescriptorSetAllocateInfo info = {
		.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.pNext              = nullptr,
		.descriptorPool     = pool,
		.descriptorSetCount = 1,
		.pSetLayouts        = &setLayout,
	};
	VkDescriptorSet set = VK_NULL_HANDLE;
	checkedVulkan(vkAllocateDescriptorSets(device.logical, &info, &set), "vkAllocateDescriptorSets");
	return set;
}

ComputePipeline createdComputePipeline(const Device& device, const PipelineInput& input) {
	const VkDescriptorSetLayout setLayout = createdSetLayout(device, input.bindings);
	const VkPipelineLayout layout         = createdPipelineLayout(device, setLayout, input.pushBytes);
	const VkDescriptorPool pool           = createdDescriptorPool(device, input.bindings);
	return ComputePipeline {
		.setLayout      = setLayout,
		.layout         = layout,
		.pipeline       = createdPipeline(device, input.words, layout),
		.descriptorPool = pool,
		.set            = allocatedSet(device, pool, setLayout),
	};
}

void destroyComputePipeline(const Device& device, const ComputePipeline& pipeline) {
	vkDestroyDescriptorPool(device.logical, pipeline.descriptorPool, nullptr);
	vkDestroyPipeline(device.logical, pipeline.pipeline, nullptr);
	vkDestroyPipelineLayout(device.logical, pipeline.layout, nullptr);
	vkDestroyDescriptorSetLayout(device.logical, pipeline.setLayout, nullptr);
}

void bindStorageImage(const Device& device, const ComputePipeline& pipeline, const ImageBinding& binding) {
	const VkDescriptorImageInfo image = {
		.sampler     = VK_NULL_HANDLE,
		.imageView   = binding.view,
		.imageLayout = VK_IMAGE_LAYOUT_GENERAL,
	};
	const VkWriteDescriptorSet write = {
		.sType            = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
		.pNext            = nullptr,
		.dstSet           = pipeline.set,
		.dstBinding       = binding.binding,
		.dstArrayElement  = 0,
		.descriptorCount  = 1,
		.descriptorType   = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
		.pImageInfo       = &image,
		.pBufferInfo      = nullptr,
		.pTexelBufferView = nullptr,
	};
	vkUpdateDescriptorSets(device.logical, 1, &write, 0, nullptr);
}

void bindSampledImage(const Device& device, const ComputePipeline& pipeline, const SampledBinding& binding) {
	const VkDescriptorImageInfo image = {
		.sampler     = binding.sampler,
		.imageView   = binding.view,
		.imageLayout = VK_IMAGE_LAYOUT_GENERAL,
	};
	const VkWriteDescriptorSet write = {
		.sType            = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
		.pNext            = nullptr,
		.dstSet           = pipeline.set,
		.dstBinding       = binding.binding,
		.dstArrayElement  = 0,
		.descriptorCount  = 1,
		.descriptorType   = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
		.pImageInfo       = &image,
		.pBufferInfo      = nullptr,
		.pTexelBufferView = nullptr,
	};
	vkUpdateDescriptorSets(device.logical, 1, &write, 0, nullptr);
}

void bindStorageBuffer(const Device& device, const ComputePipeline& pipeline, const BufferBinding& binding) {
	const VkDescriptorBufferInfo buffer = {
		.buffer = binding.buffer,
		.offset = binding.offset,
		.range  = binding.range,
	};
	const VkWriteDescriptorSet write = {
		.sType            = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
		.pNext            = nullptr,
		.dstSet           = pipeline.set,
		.dstBinding       = binding.binding,
		.dstArrayElement  = 0,
		.descriptorCount  = 1,
		.descriptorType   = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
		.pImageInfo       = nullptr,
		.pBufferInfo      = &buffer,
		.pTexelBufferView = nullptr,
	};
	vkUpdateDescriptorSets(device.logical, 1, &write, 0, nullptr);
}

void recordPipeline(VkCommandBuffer commands, const ComputePipeline& pipeline) {
	vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.pipeline);
	vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.layout, 0, 1, &pipeline.set, 0, nullptr);
}

void recordDispatch(VkCommandBuffer commands, VkExtent2D lanes, std::uint32_t side) {
	vkCmdDispatch(commands, (lanes.width + side - 1) / side, (lanes.height + side - 1) / side, 1);
}

std::span<const std::uint32_t> presentWords() {
	return presentShader;
}

std::span<const std::uint32_t> testPatternWords() {
	return testPatternShader;
}

std::span<const std::uint32_t> marchWords() {
	return marchShader;
}

std::span<const std::uint32_t> shadowWords() {
	return shadowShader;
}

std::span<const std::uint32_t> shadesWords() {
	return shadesShader;
}

std::span<const std::uint32_t> denoiseWords() {
	return denoiseShader;
}

std::span<const std::uint32_t> specularWords() {
	return specularShader;
}

std::span<const std::uint32_t> upscaleWords() {
	return upscaleShader;
}

std::span<const std::uint32_t> flatLightWords() {
	return flatLightShader;
}

}
