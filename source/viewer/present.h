#pragma once

#include "viewer/device.h"
#include "viewer/memory.h"
#include "viewer/pipeline.h"

#include <vulkan/vulkan.h>

namespace kodanuki::viewer {

/**
 * The present pass: the linear frame as the window shows it, in bytes.
 *
 * `source/shader/present.comp` runs one lane a pixel: it bends the
 * linear colour through the filmic curve (or clamps it), encodes it by
 * a plain 1/2.2 power as kodanuki's pictures are, and rounds it to 8
 * bits with an 8 by 8 Bayer dither of half a level
 * (`source/shader/dither.glsl`). The rgba8 image it writes is what the
 * swapchain takes by a plain blit and what a headless run reads back,
 * so both show the same bytes.
 */
struct Present {
	/**
	 * The pass: binding 0 the frame, binding 1 the shown image, a 32-bit
	 * push constant of flags.
	 */
	ComputePipeline pipeline;
	/**
	 * The shown image: rgba8 unorm, the encoded levels.
	 */
	StorageImage shown;
	/**
	 * Whether the levels are dithered rather than only rounded.
	 */
	bool dithered;
	/**
	 * Whether the colour bends through the filmic curve rather than
	 * clamping at one.
	 */
	bool filmic;
};

/**
 * What a present pass is made for.
 */
struct PresentInput {
	/**
	 * The linear frame it reads, rgba16f; the shown image takes its size.
	 */
	StorageImage frame;
	/**
	 * Whether the levels are dithered.
	 */
	bool dithered;
	/**
	 * Whether the colour bends through the filmic curve.
	 */
	bool filmic;
};

/**
 * Return a present pass bound to the frame it reads.
 *
 * @param device The device.
 * @param input The frame and how it is shown.
 */
Present createdPresent(const Device& device, const PresentInput& input);

/**
 * Destroy the present pass and its shown image.
 *
 * @param device The device.
 * @param present The pass.
 */
void destroyPresent(const Device& device, const Present& present);

/**
 * Record the present pass, after the frame's writes and the last
 * frame's blit of the shown image.
 *
 * @param commands The command buffer.
 * @param present The pass.
 */
void recordPresent(VkCommandBuffer commands, const Present& present);

}
