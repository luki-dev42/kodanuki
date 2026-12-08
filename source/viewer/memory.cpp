#include "viewer/memory.h"

#include <cstdio>
#include <cstdlib>

namespace kodanuki::viewer {

static std::uint32_t memoryType(const Device& device, const VkMemoryRequirements& needs, VkMemoryPropertyFlags wanted) {
	VkPhysicalDeviceMemoryProperties properties;
	vkGetPhysicalDeviceMemoryProperties(device.physical, &properties);
	for (std::uint32_t type = 0; type < properties.memoryTypeCount; ++type) {
		const bool allowed = (needs.memoryTypeBits & (1u << type)) != 0;
		if (allowed && (properties.memoryTypes[type].propertyFlags & wanted) == wanted) {
			return type;
		}
	}
	std::fprintf(stderr, "kodanuki_view: the GPU has no memory type with the wanted properties\n");
	std::exit(1);
}

static VkDeviceMemory allocatedMemory(const Device& device, const VkMemoryRequirements& needs, VkMemoryPropertyFlags wanted) {
	const VkMemoryAllocateInfo info = {
		.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext           = nullptr,
		.allocationSize  = needs.size,
		.memoryTypeIndex = memoryType(device, needs, wanted),
	};
	VkDeviceMemory memory = VK_NULL_HANDLE;
	checkedVulkan(vkAllocateMemory(device.logical, &info, nullptr, &memory), "vkAllocateMemory");
	return memory;
}

static VkBuffer createdBuffer(const Device& device, VkDeviceSize size, VkBufferUsageFlags usage) {
	const VkBufferCreateInfo info = {
		.sType                 = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
		.pNext                 = nullptr,
		.flags                 = 0,
		.size                  = size,
		.usage                 = usage,
		.sharingMode           = VK_SHARING_MODE_EXCLUSIVE,
		.queueFamilyIndexCount = 0,
		.pQueueFamilyIndices   = nullptr,
	};
	VkBuffer buffer = VK_NULL_HANDLE;
	checkedVulkan(vkCreateBuffer(device.logical, &info, nullptr, &buffer), "vkCreateBuffer");
	return buffer;
}

Buffer createdHostBuffer(const Device& device, VkDeviceSize size, VkBufferUsageFlags usage) {
	const VkBuffer buffer = createdBuffer(device, size, usage);
	VkMemoryRequirements needs;
	vkGetBufferMemoryRequirements(device.logical, buffer, &needs);
	const VkDeviceMemory memory = allocatedMemory(device, needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	checkedVulkan(vkBindBufferMemory(device.logical, buffer, memory, 0), "vkBindBufferMemory");
	void* mapped = nullptr;
	checkedVulkan(vkMapMemory(device.logical, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
	return Buffer {
		.buffer = buffer,
		.memory = memory,
		.size   = needs.size,
		.mapped = mapped,
	};
}

Buffer createdDeviceBuffer(const Device& device, VkDeviceSize size, VkBufferUsageFlags usage) {
	const VkBuffer buffer = createdBuffer(device, size, usage);
	VkMemoryRequirements needs;
	vkGetBufferMemoryRequirements(device.logical, buffer, &needs);
	const VkDeviceMemory memory = allocatedMemory(device, needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	checkedVulkan(vkBindBufferMemory(device.logical, buffer, memory, 0), "vkBindBufferMemory");
	return Buffer {
		.buffer = buffer,
		.memory = memory,
		.size   = needs.size,
		.mapped = nullptr,
	};
}

void destroyBuffer(const Device& device, const Buffer& buffer) {
	vkDestroyBuffer(device.logical, buffer.buffer, nullptr);
	vkFreeMemory(device.logical, buffer.memory, nullptr);
}

static VkImageSubresourceRange colourRange() {
	return VkImageSubresourceRange {
		.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
		.baseMipLevel   = 0,
		.levelCount     = 1,
		.baseArrayLayer = 0,
		.layerCount     = 1,
	};
}

VkImageSubresourceLayers colourLayers() {
	return VkImageSubresourceLayers {
		.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
		.mipLevel       = 0,
		.baseArrayLayer = 0,
		.layerCount     = 1,
	};
}

static VkImage createdImage(const Device& device, const ImageShape& shape) {
	const VkImageCreateInfo info = {
		.sType                 = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.pNext                 = nullptr,
		.flags                 = 0,
		.imageType             = VK_IMAGE_TYPE_2D,
		.format                = shape.format,
		.extent                = { shape.width, shape.height, 1 },
		.mipLevels             = 1,
		.arrayLayers           = 1,
		.samples               = VK_SAMPLE_COUNT_1_BIT,
		.tiling                = VK_IMAGE_TILING_OPTIMAL,
		.usage                 = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
		.sharingMode           = VK_SHARING_MODE_EXCLUSIVE,
		.queueFamilyIndexCount = 0,
		.pQueueFamilyIndices   = nullptr,
		.initialLayout         = VK_IMAGE_LAYOUT_UNDEFINED,
	};
	VkImage image = VK_NULL_HANDLE;
	checkedVulkan(vkCreateImage(device.logical, &info, nullptr, &image), "vkCreateImage");
	return image;
}

static VkComponentMapping identityComponents() {
	return VkComponentMapping {
		.r = VK_COMPONENT_SWIZZLE_IDENTITY,
		.g = VK_COMPONENT_SWIZZLE_IDENTITY,
		.b = VK_COMPONENT_SWIZZLE_IDENTITY,
		.a = VK_COMPONENT_SWIZZLE_IDENTITY,
	};
}

static VkImageView createdView(const Device& device, VkImage image, VkFormat format) {
	const VkImageViewCreateInfo info = {
		.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
		.pNext            = nullptr,
		.flags            = 0,
		.image            = image,
		.viewType         = VK_IMAGE_VIEW_TYPE_2D,
		.format           = format,
		.components       = identityComponents(),
		.subresourceRange = colourRange(),
	};
	VkImageView view = VK_NULL_HANDLE;
	checkedVulkan(vkCreateImageView(device.logical, &info, nullptr, &view), "vkCreateImageView");
	return view;
}

void recordLayoutChange(VkCommandBuffer commands, const LayoutChange& change) {
	const VkImageMemoryBarrier barrier = {
		.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.pNext               = nullptr,
		.srcAccessMask       = change.before.accesses,
		.dstAccessMask       = change.after.accesses,
		.oldLayout           = change.from,
		.newLayout           = change.to,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image               = change.image,
		.subresourceRange    = colourRange(),
	};
	vkCmdPipelineBarrier(commands, change.before.stages, change.after.stages, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

static void moveToGeneral(const Device& device, VkImage image) {
	const LayoutChange change = {
		.image  = image,
		.from   = VK_IMAGE_LAYOUT_UNDEFINED,
		.to     = VK_IMAGE_LAYOUT_GENERAL,
		.before = {
			.stages   = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
			.accesses = 0,
		},
		.after = {
			.stages   = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
			.accesses = VK_ACCESS_SHADER_WRITE_BIT,
		},
	};
	recordLayoutChange(begunCommands(device), change);
	submitAndWait(device, plainSubmission());
}

StorageImage createdStorageImage(const Device& device, const ImageShape& shape) {
	const VkImage image = createdImage(device, shape);
	VkMemoryRequirements needs;
	vkGetImageMemoryRequirements(device.logical, image, &needs);
	const VkDeviceMemory memory = allocatedMemory(device, needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	checkedVulkan(vkBindImageMemory(device.logical, image, memory, 0), "vkBindImageMemory");
	moveToGeneral(device, image);
	return StorageImage {
		.image  = image,
		.memory = memory,
		.view   = createdView(device, image, shape.format),
		.shape  = shape,
	};
}

void destroyStorageImage(const Device& device, const StorageImage& image) {
	vkDestroyImageView(device.logical, image.view, nullptr);
	vkDestroyImage(device.logical, image.image, nullptr);
	vkFreeMemory(device.logical, image.memory, nullptr);
}

VkSampler createdBilinearSampler(const Device& device) {
	const VkSamplerCreateInfo info = {
		.sType                   = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
		.pNext                   = nullptr,
		.flags                   = 0,
		.magFilter               = VK_FILTER_LINEAR,
		.minFilter               = VK_FILTER_LINEAR,
		.mipmapMode              = VK_SAMPLER_MIPMAP_MODE_NEAREST,
		.addressModeU            = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeV            = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeW            = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.mipLodBias              = 0,
		.anisotropyEnable        = VK_FALSE,
		.maxAnisotropy           = 0,
		.compareEnable           = VK_FALSE,
		.compareOp               = VK_COMPARE_OP_NEVER,
		.minLod                  = 0,
		.maxLod                  = 0,
		.borderColor             = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,
		.unnormalizedCoordinates = VK_FALSE,
	};
	VkSampler sampler = VK_NULL_HANDLE;
	checkedVulkan(vkCreateSampler(device.logical, &info, nullptr, &sampler), "vkCreateSampler");
	return sampler;
}

void recordBarrier(VkCommandBuffer commands, const Access& from, const Access& to) {
	const VkMemoryBarrier barrier = {
		.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
		.pNext         = nullptr,
		.srcAccessMask = from.accesses,
		.dstAccessMask = to.accesses,
	};
	vkCmdPipelineBarrier(commands, from.stages, to.stages, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

Access shaderWrites() {
	return Access {
		.stages   = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		.accesses = VK_ACCESS_SHADER_WRITE_BIT,
	};
}

void recordReadback(VkCommandBuffer commands, const StorageImage& image, const Buffer& buffer) {
	const Access transferRead = {
		.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
		.accesses = VK_ACCESS_TRANSFER_READ_BIT,
	};
	const Access transferWrite = {
		.stages   = VK_PIPELINE_STAGE_TRANSFER_BIT,
		.accesses = VK_ACCESS_TRANSFER_WRITE_BIT,
	};
	const Access hostRead = {
		.stages   = VK_PIPELINE_STAGE_HOST_BIT,
		.accesses = VK_ACCESS_HOST_READ_BIT,
	};
	const VkBufferImageCopy region = {
		.bufferOffset      = 0,
		.bufferRowLength   = 0,
		.bufferImageHeight = 0,
		.imageSubresource  = colourLayers(),
		.imageOffset       = { 0, 0, 0 },
		.imageExtent       = { image.shape.width, image.shape.height, 1 },
	};
	recordBarrier(commands, shaderWrites(), transferRead);
	vkCmdCopyImageToBuffer(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, buffer.buffer, 1, &region);
	recordBarrier(commands, transferWrite, hostRead);
}

Image readBackImage(const Buffer& readback, VkExtent2D size) {
	Image image               = blankImage(int(size.width), int(size.height));
	const unsigned char* rgba = static_cast<const unsigned char*>(readback.mapped);
	for (std::size_t i = 0; i < image.rgb.size(); ++i) {
		image.rgb[i] = float(rgba[4 * (i / 3) + i % 3]) / 255.0f;
	}
	return image;
}

}
