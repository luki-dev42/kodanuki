#pragma once

#include "viewer/device.h"
#include "viewer/memory.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace kodanuki::viewer {

/**
 * The window's swapchain: its images, and the semaphores between
 * acquiring an image, drawing into it and presenting it.
 *
 * Its images take 8-bit levels in sRGB's colour space as unorm bytes,
 * so a blit copies the shown image's bytes unchanged; presents wait for
 * vsync (FIFO).
 */
struct Swapchain {
	/**
	 * The swapchain.
	 */
	VkSwapchainKHR swapchain;
	/**
	 * Its images' format.
	 */
	VkFormat format;
	/**
	 * Its images' size in pixels.
	 */
	VkExtent2D extent;
	/**
	 * Its images.
	 */
	std::vector<VkImage> images;
	/**
	 * Signalled when an acquired image is free to draw into; one frame
	 * is in flight at a time, so one is enough.
	 */
	VkSemaphore acquired;
	/**
	 * Signalled when an image is drawn, one per image, since a present
	 * may still hold the last one.
	 */
	std::vector<VkSemaphore> rendered;
};

/**
 * A copy of the shown image into one of the swapchain's images.
 */
struct SwapchainBlit {
	/**
	 * The swapchain image's index.
	 */
	std::uint32_t index;
	/**
	 * The shown image, in the GENERAL layout; it is scaled to the
	 * swapchain's size.
	 */
	StorageImage shown;
};

/**
 * Return a swapchain for the window's surface.
 *
 * @param device The device.
 * @param surface The window's surface.
 * @param size The window's size in pixels, where the surface leaves it
 * open.
 */
Swapchain createdSwapchain(const Device& device, VkSurfaceKHR surface, VkExtent2D size);

/**
 * Wait until the device is idle and destroy the swapchain and its
 * semaphores.
 *
 * @param device The device.
 * @param swapchain The swapchain.
 */
void destroySwapchain(const Device& device, const Swapchain& swapchain);

/**
 * Record a linear, scaled copy of the shown image into a swapchain
 * image, leaving that image ready to present.
 *
 * @param commands The command buffer.
 * @param swapchain The swapchain.
 * @param blit The image's index and the shown image.
 */
void recordSwapchainBlit(VkCommandBuffer commands, const Swapchain& swapchain, const SwapchainBlit& blit);

}
