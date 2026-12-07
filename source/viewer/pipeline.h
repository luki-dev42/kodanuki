#pragma once

#include "viewer/device.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

namespace kodanuki::viewer {

/**
 * The lanes a side of the 8 by 8 workgroups most shaders run.
 */
constexpr std::uint32_t workgroupSide = 8;

/**
 * A compute pipeline with one descriptor set of its own and a push
 * constant block.
 */
struct ComputePipeline {
	/**
	 * The layout of its one set.
	 */
	VkDescriptorSetLayout setLayout;
	/**
	 * The pipeline's layout: the set and the push constants.
	 */
	VkPipelineLayout layout;
	/**
	 * The pipeline.
	 */
	VkPipeline pipeline;
	/**
	 * The pool its one set comes from.
	 */
	VkDescriptorPool descriptorPool;
	/**
	 * The set the shader's bindings read.
	 */
	VkDescriptorSet set;
};

/**
 * What a compute pipeline is made of.
 */
struct PipelineInput {
	/**
	 * The shader's SPIR-V words, entry point `main`.
	 */
	std::span<const std::uint32_t> words;
	/**
	 * The type of each binding of set 0, binding i at index i.
	 */
	std::vector<VkDescriptorType> bindings;
	/**
	 * The size of the push constant block in bytes, 0 for none.
	 */
	std::uint32_t pushBytes;
};

/**
 * A storage image bound to one binding of a pipeline's set.
 */
struct ImageBinding {
	/**
	 * The binding's index.
	 */
	std::uint32_t binding;
	/**
	 * The image's view, in the GENERAL layout.
	 */
	VkImageView view;
};

/**
 * An image read through a sampler, bound to one binding of a pipeline's
 * set.
 */
struct SampledBinding {
	/**
	 * The binding's index.
	 */
	std::uint32_t binding;
	/**
	 * The image's view, in the GENERAL layout.
	 */
	VkImageView view;
	/**
	 * The sampler.
	 */
	VkSampler sampler;
};

/**
 * A stretch of a buffer bound to one binding of a pipeline's set.
 */
struct BufferBinding {
	/**
	 * The binding's index.
	 */
	std::uint32_t binding;
	/**
	 * The buffer.
	 */
	VkBuffer buffer;
	/**
	 * Where the stretch starts, in bytes.
	 */
	VkDeviceSize offset;
	/**
	 * Its length in bytes, or VK_WHOLE_SIZE for the rest of the buffer.
	 */
	VkDeviceSize range;
};

/**
 * Return a compute pipeline with its set allocated.
 *
 * The driver compiles the shader here; nothing of it is kept on disk.
 *
 * @param device The device.
 * @param input The shader, the bindings and the push constant size.
 */
ComputePipeline createdComputePipeline(const Device& device, const PipelineInput& input);

/**
 * Destroy a compute pipeline, its layouts and its set's pool.
 *
 * @param device The device.
 * @param pipeline The pipeline.
 */
void destroyComputePipeline(const Device& device, const ComputePipeline& pipeline);

/**
 * Point a binding of a pipeline's set at a storage image.
 *
 * Only while no submitted frame reads the set.
 *
 * @param device The device.
 * @param pipeline The pipeline.
 * @param binding The binding and the image's view.
 */
void bindStorageImage(const Device& device, const ComputePipeline& pipeline, const ImageBinding& binding);

/**
 * Point a binding of a pipeline's set at an image and its sampler.
 *
 * Only while no submitted frame reads the set.
 *
 * @param device The device.
 * @param pipeline The pipeline.
 * @param binding The binding, the image's view and the sampler.
 */
void bindSampledImage(const Device& device, const ComputePipeline& pipeline, const SampledBinding& binding);

/**
 * Point a binding of a pipeline's set at a stretch of a storage buffer.
 *
 * Only while no submitted frame reads the set.
 *
 * @param device The device.
 * @param pipeline The pipeline.
 * @param binding The binding and the buffer's stretch.
 */
void bindStorageBuffer(const Device& device, const ComputePipeline& pipeline, const BufferBinding& binding);

/**
 * Record the binding of a compute pipeline and its set.
 *
 * @param commands The command buffer.
 * @param pipeline The pipeline.
 */
void recordPipeline(VkCommandBuffer commands, const ComputePipeline& pipeline);

/**
 * Record a dispatch of square workgroups over an image, one lane a
 * pixel; the shader skips the lanes outside it.
 *
 * @param commands The command buffer.
 * @param lanes The image's size in pixels.
 * @param side The lanes a workgroup a side, the shader's local size.
 */
void recordDispatch(VkCommandBuffer commands, VkExtent2D lanes, std::uint32_t side);

/**
 * Return the SPIR-V of `source/shader/present.comp`, compiled by glslc
 * at build time.
 */
std::span<const std::uint32_t> presentWords();

/**
 * Return the SPIR-V of `source/shader/test_pattern.comp`, compiled by
 * glslc at build time.
 */
std::span<const std::uint32_t> testPatternWords();

/**
 * Return the SPIR-V of `source/shader/march.comp`, compiled by glslc at
 * build time.
 */
std::span<const std::uint32_t> marchWords();

/**
 * Return the SPIR-V of `source/shader/shadow.comp`, compiled by glslc
 * at build time.
 */
std::span<const std::uint32_t> shadowWords();

/**
 * Return the SPIR-V of `source/shader/shades.comp`, compiled by glslc
 * at build time.
 */
std::span<const std::uint32_t> shadesWords();

/**
 * Return the SPIR-V of `source/shader/denoise.comp`, compiled by glslc
 * at build time.
 */
std::span<const std::uint32_t> denoiseWords();

/**
 * Return the SPIR-V of `source/shader/specular.comp`, compiled by glslc
 * at build time.
 */
std::span<const std::uint32_t> specularWords();

/**
 * Return the SPIR-V of `source/shader/upscale.comp`, compiled by glslc
 * at build time.
 */
std::span<const std::uint32_t> upscaleWords();

/**
 * Return the SPIR-V of `source/shader/light.comp` without the scene's
 * patterns, compiled by glslc at build time: every pattern reads 0.5,
 * so a patterned material shows its ramp's middle, a flat colour. The
 * light pass takes it where glslc cannot compile the scene's patterns
 * at load.
 */
std::span<const std::uint32_t> flatLightWords();

}
