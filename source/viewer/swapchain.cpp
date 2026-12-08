#include "viewer/swapchain.h"

#include <algorithm>

namespace kodanuki::viewer {

static std::vector<VkSurfaceFormatKHR> surfaceFormats(const Device& device, VkSurfaceKHR surface) {
	std::uint32_t count = 0;
	vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical, surface, &count, nullptr);
	std::vector<VkSurfaceFormatKHR> formats(count);
	vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical, surface, &count, formats.data());
	return formats;
}

static bool takesBytes(const VkSurfaceFormatKHR& format) {
	const bool unorm = format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM;
	return unorm && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
}

static VkSurfaceFormatKHR pickedFormat(const Device& device, VkSurfaceKHR surface) {
	const std::vector<VkSurfaceFormatKHR> formats = surfaceFormats(device, surface);
	for (const VkSurfaceFormatKHR& format : formats) {
		if (takesBytes(format)) {
			return format;
		}
	}
	return formats.at(0);
}

static VkExtent2D pickedExtent(const VkSurfaceCapabilitiesKHR& capabilities, VkExtent2D size) {
	if (capabilities.currentExtent.width != UINT32_MAX) {
		return capabilities.currentExtent;
	}
	const std::uint32_t width  = std::clamp(size.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
	const std::uint32_t height = std::clamp(size.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
	return { width, height };
}

static std::uint32_t imageCount(const VkSurfaceCapabilitiesKHR& capabilities) {
	const std::uint32_t wanted = std::max(capabilities.minImageCount, 2u);
	return capabilities.maxImageCount != 0 ? std::min(wanted, capabilities.maxImageCount) : wanted;
}

static VkSemaphore createdSemaphore(const Device& device) {
	const VkSemaphoreCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
	};
	VkSemaphore semaphore = VK_NULL_HANDLE;
	checkedVulkan(vkCreateSemaphore(device.logical, &info, nullptr, &semaphore), "vkCreateSemaphore");
	return semaphore;
}

static std::vector<VkImage> swapchainImages(const Device& device, VkSwapchainKHR swapchain) {
	std::uint32_t count = 0;
	vkGetSwapchainImagesKHR(device.logical, swapchain, &count, nullptr);
	std::vector<VkImage> images(count);
	vkGetSwapchainImagesKHR(device.logical, swapchain, &count, images.data());
	return images;
}

static std::vector<VkSemaphore> createdSemaphores(const Device& device, std::size_t count) {
	std::vector<VkSemaphore> semaphores;
	for (std::size_t i = 0; i < count; ++i) {
		semaphores.push_back(createdSemaphore(device));
	}
	return semaphores;
}

Swapchain createdSwapchain(const Device& device, VkSurfaceKHR surface, VkExtent2D size) {
	VkSurfaceCapabilitiesKHR capabilities;
	checkedVulkan(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physical, surface, &capabilities), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
	const VkSurfaceFormatKHR format     = pickedFormat(device, surface);
	const VkExtent2D extent             = pickedExtent(capabilities, size);
	const VkSwapchainCreateInfoKHR info = {
		.sType                 = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
		.pNext                 = nullptr,
		.flags                 = 0,
		.surface               = surface,
		.minImageCount         = imageCount(capabilities),
		.imageFormat           = format.format,
		.imageColorSpace       = format.colorSpace,
		.imageExtent           = extent,
		.imageArrayLayers      = 1,
		.imageUsage            = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
		.imageSharingMode      = VK_SHARING_MODE_EXCLUSIVE,
		.queueFamilyIndexCount = 0,
		.pQueueFamilyIndices   = nullptr,
		.preTransform          = capabilities.currentTransform,
		.compositeAlpha        = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
		.presentMode           = VK_PRESENT_MODE_FIFO_KHR,
		.clipped               = VK_TRUE,
		.oldSwapchain          = VK_NULL_HANDLE,
	};
	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	checkedVulkan(vkCreateSwapchainKHR(device.logical, &info, nullptr, &swapchain), "vkCreateSwapchainKHR");
	const std::vector<VkImage> images = swapchainImages(device, swapchain);
	return Swapchain {
		.swapchain = swapchain,
		.format    = format.format,
		.extent    = extent,
		.images    = images,
		.acquired  = createdSemaphore(device),
		.rendered  = createdSemaphores(device, images.size()),
	};
}

void destroySwapchain(const Device& device, const Swapchain& swapchain) {
	vkDeviceWaitIdle(device.logical);
	for (const VkSemaphore semaphore : swapchain.rendered) {
		vkDestroySemaphore(device.logical, semaphore, nullptr);
	}
	vkDestroySemaphore(device.logical, swapchain.acquired, nullptr);
	vkDestroySwapchainKHR(device.logical, swapchain.swapchain, nullptr);
}

static LayoutChange toTransferTarget(VkImage image) {
	return LayoutChange {
		.image  = image,
		.from   = VK_IMAGE_LAYOUT_UNDEFINED,
		.to     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		.before = {
			.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
			.accesses = 0,
		},
		.after = {
			.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
			.accesses = VK_ACCESS_TRANSFER_WRITE_BIT,
		},
	};
}

static LayoutChange toPresented(VkImage image) {
	return LayoutChange {
		.image  = image,
		.from   = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		.to     = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
		.before = {
			.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
			.accesses = VK_ACCESS_TRANSFER_WRITE_BIT,
		},
		.after = {
			.stages   = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
			.accesses = 0,
		},
	};
}

static VkImageBlit scaledBlit(const StorageImage& shown, VkExtent2D extent) {
	return VkImageBlit {
		.srcSubresource = colourLayers(),
		.srcOffsets     = {
			{ 0, 0, 0 },
			{ std::int32_t(shown.shape.width), std::int32_t(shown.shape.height), 1 },
		},
		.dstSubresource = colourLayers(),
		.dstOffsets     = {
			{ 0, 0, 0 },
			{ std::int32_t(extent.width), std::int32_t(extent.height), 1 },
		},
	};
}

void recordSwapchainBlit(VkCommandBuffer commands, const Swapchain& swapchain, const SwapchainBlit& blit) {
	const VkImage target  = swapchain.images[blit.index];
	const Access transfer = {
		.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
		.accesses = VK_ACCESS_TRANSFER_READ_BIT,
	};
	const VkImageBlit region = scaledBlit(blit.shown, swapchain.extent);
	recordBarrier(commands, shaderWrites(), transfer);
	recordLayoutChange(commands, toTransferTarget(target));
	vkCmdBlitImage(commands, blit.shown.image, VK_IMAGE_LAYOUT_GENERAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
	recordLayoutChange(commands, toPresented(target));
}

}
