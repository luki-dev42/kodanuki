#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace kodanuki::viewer {

/**
 * The Vulkan instance, and the messenger that prints the validation
 * layer's messages where it runs.
 */
struct Instance {
	/**
	 * The instance.
	 */
	VkInstance instance;
	/**
	 * The validation messenger, or null without validation.
	 */
	VkDebugUtilsMessengerEXT messenger;
};

/**
 * What an instance is opened with.
 */
struct InstanceInput {
	/**
	 * The instance extensions a window needs (SDL names them); none
	 * headless.
	 */
	std::vector<const char*> extensions;
	/**
	 * Whether the Khronos validation layer runs; its warnings and errors
	 * go to stderr.
	 */
	bool validate;
};

/**
 * The GPU the viewer draws on: its device, its one queue, and one
 * command buffer with a fence for work that is submitted and waited
 * for.
 */
struct Device {
	/**
	 * The physical device.
	 */
	VkPhysicalDevice physical;
	/**
	 * Its properties: the name and the timestamp period.
	 */
	VkPhysicalDeviceProperties properties;
	/**
	 * The logical device.
	 */
	VkDevice logical;
	/**
	 * The queue family: it computes, does graphics (blits), writes
	 * timestamps, and presents to the window's surface if there is one.
	 */
	std::uint32_t family;
	/**
	 * The family's one queue.
	 */
	VkQueue queue;
	/**
	 * The pool the command buffer comes from.
	 */
	VkCommandPool commandPool;
	/**
	 * The command buffer every frame is recorded into.
	 */
	VkCommandBuffer commands;
	/**
	 * Signalled when the submitted commands are done.
	 */
	VkFence done;
	/**
	 * Whether the device maps host memory as buffers
	 * (VK_EXT_external_memory_host), which a scene's tree needs.
	 */
	bool hostImport;
	/**
	 * The alignment a host pointer it maps must have, in bytes.
	 */
	VkDeviceSize importAlignment;
};

/**
 * The semaphores a submission waits on and signals, each null for none.
 */
struct Submission {
	/**
	 * Waited on before the commands' first transfer (an acquired
	 * swapchain image).
	 */
	VkSemaphore wait;
	/**
	 * Signalled when the commands are done (a present waits on it).
	 */
	VkSemaphore signal;
};

/**
 * Exit with a message naming the call when a Vulkan call failed.
 *
 * @param result What the call returned.
 * @param call The call's name.
 */
void checkedVulkan(VkResult result, const char* call);

/**
 * Return a new Vulkan 1.3 instance.
 *
 * @param input The extensions and whether validation runs.
 */
Instance openedInstance(const InstanceInput& input);

/**
 * Destroy the instance and its messenger, after the device and anything
 * else made from it (a surface).
 *
 * @param instance The instance.
 */
void closeInstance(const Instance& instance);

/**
 * Return the first GPU that is not a CPU, with a queue family that
 * computes, does graphics, writes timestamps and presents to the
 * surface, opened with its queue, command buffer and fence.
 *
 * Its shaders may store single bytes (8-bit storage, 8-bit integers),
 * and it maps host memory as buffers where it can
 * (VK_EXT_external_memory_host).
 *
 * No such GPU prints a message and exits 1.
 *
 * @param instance The instance.
 * @param surface The window's surface, or null headless; with one, the
 * swapchain extension is enabled.
 */
Device openedDevice(const Instance& instance, VkSurfaceKHR surface);

/**
 * Wait until the device is idle and destroy it with its pool and fence.
 *
 * @param device The device.
 */
void closeDevice(const Device& device);

/**
 * Return the device's command buffer, reset and begun for one submit.
 *
 * @param device The device.
 */
VkCommandBuffer begunCommands(const Device& device);

/**
 * End the command buffer, submit it with the semaphores, and wait for
 * it.
 *
 * The wait is bounded to five seconds: a frame that takes that long
 * is a bug, and must not stall the desktop; it prints a message and
 * exits 1.
 *
 * @param device The device.
 * @param submission The semaphores.
 */
void submitAndWait(const Device& device, const Submission& submission);

/**
 * Return a submission that waits on nothing and signals nothing.
 */
Submission plainSubmission();

}
