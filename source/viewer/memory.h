#pragma once

#include "shared/image.h"
#include "viewer/device.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace kodanuki::viewer {

/**
 * A buffer with its own device allocation.
 */
struct Buffer {
	/**
	 * The buffer.
	 */
	VkBuffer buffer;
	/**
	 * Its allocation.
	 */
	VkDeviceMemory memory;
	/**
	 * The allocation's size in bytes.
	 */
	VkDeviceSize size;
	/**
	 * Where the host sees it, kept mapped while it lives.
	 */
	void* mapped;
};

/**
 * What a storage image is made as.
 */
struct ImageShape {
	/**
	 * The width in pixels.
	 */
	std::uint32_t width;
	/**
	 * The height in pixels.
	 */
	std::uint32_t height;
	/**
	 * The texel format, such as rgba16f for a linear frame or rgba8 for
	 * the shown bytes.
	 */
	VkFormat format;
};

/**
 * A device-local 2D image that shaders write and sample and transfers
 * read and write, with its own allocation and a view; it lives in the
 * GENERAL layout.
 */
struct StorageImage {
	/**
	 * The image.
	 */
	VkImage image;
	/**
	 * Its allocation.
	 */
	VkDeviceMemory memory;
	/**
	 * The view the shaders bind.
	 */
	VkImageView view;
	/**
	 * Its size and format.
	 */
	ImageShape shape;
};

/**
 * Stages of a pipeline and the memory accesses made in them.
 */
struct Access {
	/**
	 * The stages.
	 */
	VkPipelineStageFlags stages;
	/**
	 * The accesses.
	 */
	VkAccessFlags accesses;
};

/**
 * A change of an image's layout, with the barrier that orders it.
 */
struct LayoutChange {
	/**
	 * The image.
	 */
	VkImage image;
	/**
	 * The layout it leaves; UNDEFINED drops its content.
	 */
	VkImageLayout from;
	/**
	 * The layout it enters.
	 */
	VkImageLayout to;
	/**
	 * The stages and accesses that come first.
	 */
	Access before;
	/**
	 * The stages and accesses that wait for the change.
	 */
	Access after;
};

/**
 * Return a buffer the host maps and reads or writes, coherent and kept
 * mapped.
 *
 * @param device The device.
 * @param size The size in bytes.
 * @param usage What the buffer is used for.
 */
Buffer createdHostBuffer(const Device& device, VkDeviceSize size, VkBufferUsageFlags usage);

/**
 * Return a buffer in the device's own memory, which only the GPU
 * reads and writes; `mapped` is null.
 *
 * @param device The device.
 * @param size The size in bytes.
 * @param usage What the buffer is used for.
 */
Buffer createdDeviceBuffer(const Device& device, VkDeviceSize size, VkBufferUsageFlags usage);

/**
 * Destroy a buffer and free its allocation.
 *
 * @param device The device.
 * @param buffer The buffer.
 */
void destroyBuffer(const Device& device, const Buffer& buffer);

/**
 * Return a storage image, already moved into the GENERAL layout, the one
 * layout it is used in.
 *
 * @param device The device.
 * @param shape Its size and format.
 */
StorageImage createdStorageImage(const Device& device, const ImageShape& shape);

/**
 * Destroy a storage image, its view and its allocation.
 *
 * @param device The device.
 * @param image The image.
 */
void destroyStorageImage(const Device& device, const StorageImage& image);

/**
 * Return a sampler that reads an image's one level bilinearly, clamped
 * at its edges; destroyed with vkDestroySampler.
 *
 * @param device The device.
 */
VkSampler createdBilinearSampler(const Device& device);

/**
 * Return the subresource range of a colour image's one level and layer.
 */
VkImageSubresourceRange colourRange();

/**
 * Return the subresource layers of a colour image's one level and
 * layer.
 */
VkImageSubresourceLayers colourLayers();

/**
 * Return the compute shaders' writes, the access most barriers wait
 * for.
 */
Access shaderWrites();

/**
 * Record a memory barrier between two stages.
 *
 * @param commands The command buffer.
 * @param from The stages and accesses that come first.
 * @param to The stages and accesses that wait for them.
 */
void recordBarrier(VkCommandBuffer commands, const Access& from, const Access& to);

/**
 * Record a change of a colour image's layout.
 *
 * @param commands The command buffer.
 * @param change The image, its layouts and the stages around the
 * change.
 */
void recordLayoutChange(VkCommandBuffer commands, const LayoutChange& change);

/**
 * Record a copy of a storage image into a host buffer, with the barriers
 * before it (after the shaders' writes) and after it (before the host
 * reads it).
 *
 * @param commands The command buffer.
 * @param image The image, in the GENERAL layout.
 * @param buffer The buffer, four bytes a texel for rgba8.
 */
void recordReadback(VkCommandBuffer commands, const StorageImage& image, const Buffer& buffer);

/**
 * Return the rgba8 bytes a read back left in a host buffer as an image
 * of shares (byte / 255), alpha dropped: writeUngradedPpm() writes the
 * same bytes back.
 *
 * @param readback The host buffer, four bytes a pixel.
 * @param size The image's size in pixels.
 */
Image readBackImage(const Buffer& readback, VkExtent2D size);

}
