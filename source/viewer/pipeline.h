#pragma once

#include "viewer/device.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

namespace kodanuki::viewer {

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
 * Record the binding of a compute pipeline and its set.
 *
 * @param commands The command buffer.
 * @param pipeline The pipeline.
 */
void recordPipeline(VkCommandBuffer commands, const ComputePipeline& pipeline);

/**
 * Record a dispatch of 8 by 8 lanes a workgroup over an image, one lane
 * a pixel; the shader skips the lanes outside it.
 *
 * @param commands The command buffer.
 * @param width The image's width in pixels.
 * @param height The image's height in pixels.
 */
void recordDispatch(VkCommandBuffer commands, std::uint32_t width, std::uint32_t height);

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

}
