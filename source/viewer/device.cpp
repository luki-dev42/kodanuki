#include "viewer/device.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace kodanuki::viewer {

struct PickedDevice {
	VkPhysicalDevice physical;
	VkPhysicalDeviceProperties properties;
	std::uint32_t family;
};

constexpr std::uint64_t fenceTimeout = 5'000'000'000ull;

void checkedVulkan(VkResult result, const char* call) {
	if (result != VK_SUCCESS) {
		std::fprintf(stderr, "kodanuki_view: %s failed: VkResult %d\n", call, int(result));
		std::exit(1);
	}
}

static VKAPI_ATTR VkBool32 VKAPI_CALL printValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
	std::fprintf(stderr, "validation: %s\n", data->pMessage);
	return VK_FALSE;
}

static VkDebugUtilsMessengerCreateInfoEXT messengerInfo() {
	return VkDebugUtilsMessengerCreateInfoEXT {
		.sType           = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
		.pNext           = nullptr,
		.flags           = 0,
		.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
		.messageType     = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
		.pfnUserCallback = printValidationMessage,
		.pUserData       = nullptr,
	};
}

static std::vector<const char*> enabledInstanceExtensions(const InstanceInput& input) {
	std::vector<const char*> extensions = input.extensions;
	if (input.validate) {
		extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
	}
	return extensions;
}

static std::vector<const char*> validationLayers(bool validate) {
	if (!validate) {
		return {};
	}
	return { "VK_LAYER_KHRONOS_validation" };
}

static VkDebugUtilsMessengerEXT createdMessenger(VkInstance instance, const VkDebugUtilsMessengerCreateInfoEXT& info) {
	const auto create                  = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
	VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
	checkedVulkan(create(instance, &info, nullptr, &messenger), "vkCreateDebugUtilsMessengerEXT");
	return messenger;
}

Instance openedInstance(const InstanceInput& input) {
	const VkApplicationInfo application = {
		.sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO,
		.pNext              = nullptr,
		.pApplicationName   = "kodanuki_view",
		.applicationVersion = 0,
		.pEngineName        = nullptr,
		.engineVersion      = 0,
		.apiVersion         = VK_API_VERSION_1_3,
	};
	const std::vector<const char*> extensions        = enabledInstanceExtensions(input);
	const std::vector<const char*> layers            = validationLayers(input.validate);
	const VkDebugUtilsMessengerCreateInfoEXT watched = messengerInfo();
	const VkInstanceCreateInfo info                  = {
		.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
		.pNext                   = input.validate ? &watched : nullptr,
		.flags                   = 0,
		.pApplicationInfo        = &application,
		.enabledLayerCount       = std::uint32_t(layers.size()),
		.ppEnabledLayerNames     = layers.data(),
		.enabledExtensionCount   = std::uint32_t(extensions.size()),
		.ppEnabledExtensionNames = extensions.data(),
	};
	VkInstance instance = VK_NULL_HANDLE;
	checkedVulkan(vkCreateInstance(&info, nullptr, &instance), "vkCreateInstance");
	return Instance {
		.instance  = instance,
		.messenger = input.validate ? createdMessenger(instance, watched) : VK_NULL_HANDLE,
	};
}

void closeInstance(const Instance& instance) {
	if (instance.messenger != VK_NULL_HANDLE) {
		const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance.instance, "vkDestroyDebugUtilsMessengerEXT"));
		destroy(instance.instance, instance.messenger, nullptr);
	}
	vkDestroyInstance(instance.instance, nullptr);
}

static std::vector<VkQueueFamilyProperties> queueFamilies(VkPhysicalDevice physical) {
	std::uint32_t count = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
	std::vector<VkQueueFamilyProperties> families(count);
	vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
	return families;
}

static bool familyComputes(const VkQueueFamilyProperties& family) {
	const VkQueueFlags needed = VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT;
	return (family.queueFlags & needed) == needed && family.timestampValidBits != 0;
}

static bool familyPresents(VkPhysicalDevice physical, std::uint32_t family, VkSurfaceKHR surface) {
	if (surface == VK_NULL_HANDLE) {
		return true;
	}
	VkBool32 presents = VK_FALSE;
	vkGetPhysicalDeviceSurfaceSupportKHR(physical, family, surface, &presents);
	return presents == VK_TRUE;
}

static int usableFamily(VkPhysicalDevice physical, VkSurfaceKHR surface) {
	const std::vector<VkQueueFamilyProperties> families = queueFamilies(physical);
	for (std::uint32_t family = 0; family < families.size(); ++family) {
		if (familyComputes(families[family]) && familyPresents(physical, family, surface)) {
			return int(family);
		}
	}
	return -1;
}

static std::vector<VkPhysicalDevice> physicalDevices(VkInstance instance) {
	std::uint32_t count = 0;
	vkEnumeratePhysicalDevices(instance, &count, nullptr);
	std::vector<VkPhysicalDevice> devices(count);
	vkEnumeratePhysicalDevices(instance, &count, devices.data());
	return devices;
}

static PickedDevice pickedDevice(const Instance& instance, VkSurfaceKHR surface) {
	for (VkPhysicalDevice physical : physicalDevices(instance.instance)) {
		VkPhysicalDeviceProperties properties;
		vkGetPhysicalDeviceProperties(physical, &properties);
		const int family = usableFamily(physical, surface);
		if (properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU && family >= 0) {
			return PickedDevice {
				.physical   = physical,
				.properties = properties,
				.family     = std::uint32_t(family),
			};
		}
	}
	std::fprintf(stderr, "kodanuki_view: no Vulkan GPU with a queue that computes, does graphics and writes timestamps\n");
	std::exit(1);
}

static bool importsHost(VkPhysicalDevice physical) {
	std::uint32_t count = 0;
	vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr);
	std::vector<VkExtensionProperties> available(count);
	vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, available.data());
	return std::ranges::any_of(available, [](const VkExtensionProperties& extension) {
		return std::string(extension.extensionName) == VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
	});
}

static VkDeviceSize importAlignmentOf(VkPhysicalDevice physical) {
	VkPhysicalDeviceExternalMemoryHostPropertiesEXT host = {};
	host.sType                                           = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT;
	VkPhysicalDeviceProperties2 properties               = {};
	properties.sType                                     = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	properties.pNext                                     = &host;
	vkGetPhysicalDeviceProperties2(physical, &properties);
	return host.minImportedHostPointerAlignment;
}

static std::vector<const char*> deviceExtensions(VkPhysicalDevice physical, VkSurfaceKHR surface) {
	std::vector<const char*> extensions;
	if (surface != VK_NULL_HANDLE) {
		extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
	}
	if (importsHost(physical)) {
		extensions.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
	}
	return extensions;
}

static VkPhysicalDeviceVulkan12Features byteFeatures() {
	VkPhysicalDeviceVulkan12Features features = {};
	features.sType                            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
	features.storageBuffer8BitAccess          = VK_TRUE;
	features.shaderInt8                       = VK_TRUE;
	return features;
}

static VkPhysicalDeviceFeatures imageFeatures() {
	VkPhysicalDeviceFeatures features          = {};
	features.shaderStorageImageExtendedFormats = VK_TRUE;
	return features;
}

static VkDevice createdLogicalDevice(const PickedDevice& picked, VkSurfaceKHR surface) {
	const float priority                = 1;
	const VkDeviceQueueCreateInfo queue = {
		.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
		.pNext            = nullptr,
		.flags            = 0,
		.queueFamilyIndex = picked.family,
		.queueCount       = 1,
		.pQueuePriorities = &priority,
	};
	const std::vector<const char*> extensions       = deviceExtensions(picked.physical, surface);
	const VkPhysicalDeviceVulkan12Features features = byteFeatures();
	const VkPhysicalDeviceFeatures images           = imageFeatures();
	const VkDeviceCreateInfo info                   = {
		.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
		.pNext                   = &features,
		.flags                   = 0,
		.queueCreateInfoCount    = 1,
		.pQueueCreateInfos       = &queue,
		.enabledLayerCount       = 0,
		.ppEnabledLayerNames     = nullptr,
		.enabledExtensionCount   = std::uint32_t(extensions.size()),
		.ppEnabledExtensionNames = extensions.data(),
		.pEnabledFeatures        = &images,
	};
	VkDevice logical = VK_NULL_HANDLE;
	checkedVulkan(vkCreateDevice(picked.physical, &info, nullptr, &logical), "vkCreateDevice");
	return logical;
}

static VkCommandPool createdCommandPool(VkDevice logical, std::uint32_t family) {
	const VkCommandPoolCreateInfo info = {
		.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
		.pNext            = nullptr,
		.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
		.queueFamilyIndex = family,
	};
	VkCommandPool pool = VK_NULL_HANDLE;
	checkedVulkan(vkCreateCommandPool(logical, &info, nullptr, &pool), "vkCreateCommandPool");
	return pool;
}

static VkCommandBuffer allocatedCommands(VkDevice logical, VkCommandPool pool) {
	const VkCommandBufferAllocateInfo info = {
		.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.pNext              = nullptr,
		.commandPool        = pool,
		.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = 1,
	};
	VkCommandBuffer commands = VK_NULL_HANDLE;
	checkedVulkan(vkAllocateCommandBuffers(logical, &info, &commands), "vkAllocateCommandBuffers");
	return commands;
}

static VkFence createdFence(VkDevice logical) {
	const VkFenceCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
	};
	VkFence fence = VK_NULL_HANDLE;
	checkedVulkan(vkCreateFence(logical, &info, nullptr, &fence), "vkCreateFence");
	return fence;
}

Device openedDevice(const Instance& instance, VkSurfaceKHR surface) {
	const PickedDevice picked = pickedDevice(instance, surface);
	const VkDevice logical    = createdLogicalDevice(picked, surface);
	VkQueue queue             = VK_NULL_HANDLE;
	vkGetDeviceQueue(logical, picked.family, 0, &queue);
	const VkCommandPool pool = createdCommandPool(logical, picked.family);
	return Device {
		.physical        = picked.physical,
		.properties      = picked.properties,
		.logical         = logical,
		.family          = picked.family,
		.queue           = queue,
		.commandPool     = pool,
		.commands        = allocatedCommands(logical, pool),
		.done            = createdFence(logical),
		.hostImport      = importsHost(picked.physical),
		.importAlignment = importsHost(picked.physical) ? importAlignmentOf(picked.physical) : 0,
	};
}

void closeDevice(const Device& device) {
	vkDeviceWaitIdle(device.logical);
	vkDestroyFence(device.logical, device.done, nullptr);
	vkDestroyCommandPool(device.logical, device.commandPool, nullptr);
	vkDestroyDevice(device.logical, nullptr);
}

VkCommandBuffer begunCommands(const Device& device) {
	checkedVulkan(vkResetCommandBuffer(device.commands, 0), "vkResetCommandBuffer");
	const VkCommandBufferBeginInfo begin = {
		.sType            = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.pNext            = nullptr,
		.flags            = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
		.pInheritanceInfo = nullptr,
	};
	checkedVulkan(vkBeginCommandBuffer(device.commands, &begin), "vkBeginCommandBuffer");
	return device.commands;
}

void submitAndWait(const Device& device, const Submission& submission) {
	checkedVulkan(vkEndCommandBuffer(device.commands), "vkEndCommandBuffer");
	const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
	const VkSubmitInfo submit            = {
		.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		.pNext                = nullptr,
		.waitSemaphoreCount   = submission.wait != VK_NULL_HANDLE ? 1u : 0u,
		.pWaitSemaphores      = &submission.wait,
		.pWaitDstStageMask    = &waitStage,
		.commandBufferCount   = 1,
		.pCommandBuffers      = &device.commands,
		.signalSemaphoreCount = submission.signal != VK_NULL_HANDLE ? 1u : 0u,
		.pSignalSemaphores    = &submission.signal,
	};
	checkedVulkan(vkQueueSubmit(device.queue, 1, &submit, device.done), "vkQueueSubmit");
	checkedVulkan(vkWaitForFences(device.logical, 1, &device.done, VK_TRUE, fenceTimeout), "vkWaitForFences");
	checkedVulkan(vkResetFences(device.logical, 1, &device.done), "vkResetFences");
}

Submission plainSubmission() {
	return Submission {
		.wait   = VK_NULL_HANDLE,
		.signal = VK_NULL_HANDLE,
	};
}

}
