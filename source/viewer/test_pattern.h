#pragma once

#include "viewer/device.h"
#include "viewer/memory.h"
#include "viewer/pipeline.h"
#include "viewer/present.h"
#include "viewer/timing.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace kodanuki::viewer {

/**
 * The viewer's frame without a scene: a fixed pattern and the present
 * pass, which check the device, the passes, the window and a headless
 * run.
 *
 * `source/shader/test_pattern.comp` writes the linear frame: a red to
 * green ramp across it, a blue ramp down it, and a white 32-pixel
 * checker over its top left quarter.
 */
struct TestFrame {
	/**
	 * The linear frame, rgba16f.
	 */
	StorageImage frame;
	/**
	 * The pattern's pass: binding 0 the frame.
	 */
	ComputePipeline pattern;
	/**
	 * The present pass; its shown image is what the window blits and a
	 * headless run reads back.
	 */
	Present present;
};

/**
 * Return a test frame of the given size, dithered and filmic.
 *
 * @param device The device.
 * @param width The width in pixels.
 * @param height The height in pixels.
 */
TestFrame createdTestFrame(const Device& device, std::uint32_t width, std::uint32_t height);

/**
 * Destroy a test frame's images and passes.
 *
 * @param device The device.
 * @param frame The frame.
 */
void destroyTestFrame(const Device& device, const TestFrame& frame);

/**
 * Return the names of a test frame's passes in the order it runs them:
 * `pattern`, `present`.
 */
std::vector<std::string> testFramePasses();

/**
 * Record the pattern and the present pass, each between its two
 * timestamps; after them the shown image holds the frame's bytes.
 *
 * @param commands The command buffer.
 * @param frame The frame.
 * @param timing Timestamps for the passes of `testFramePasses()`.
 */
void recordTestFrame(VkCommandBuffer commands, const TestFrame& frame, const Timing& timing);

}
