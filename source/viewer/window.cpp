#include "viewer/window.h"
#include "viewer/device.h"
#include "viewer/swapchain.h"
#include "viewer/test_pattern.h"
#include "viewer/timing.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace kodanuki::viewer {

using Clock = std::chrono::steady_clock;

struct WindowEvents {
	bool quit;
	bool resized;
};

struct WindowView {
	SDL_Window* window;
	Instance instance;
	VkSurfaceKHR surface;
	Device device;
	TestFrame frame;
	Timing timing;
};

struct WindowLoop {
	Swapchain swapchain;
	bool resized;
	int presented;
};

constexpr std::chrono::microseconds frameInterval { 1'000'000 / 30 };
constexpr std::uint64_t acquireTimeout = 1'000'000'000ull;

void exitWithSdlError(const char* what) {
	std::fprintf(stderr, "kodanuki_view: %s: %s\n", what, SDL_GetError());
	std::exit(1);
}

void checkedSdl(bool succeeded, const char* what) {
	if (!succeeded) {
		exitWithSdlError(what);
	}
}

std::vector<const char*> windowInstanceExtensions() {
	Uint32 count             = 0;
	const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
	if (names == nullptr) {
		exitWithSdlError("cannot name Vulkan's instance extensions");
	}
	return std::vector<const char*>(names, names + count);
}

SDL_Window* openedSdlWindow(const ViewerOptions& options) {
	checkedSdl(SDL_Init(SDL_INIT_VIDEO), "cannot start SDL");
	SDL_Window* window = SDL_CreateWindow("kodanuki_view", int(options.width), int(options.height), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
	if (window == nullptr) {
		exitWithSdlError("cannot open a window");
	}
	return window;
}

VkSurfaceKHR createdSurface(SDL_Window* window, const Instance& instance) {
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	checkedSdl(SDL_Vulkan_CreateSurface(window, instance.instance, nullptr, &surface), "cannot create a Vulkan surface");
	return surface;
}

WindowView openedWindowView(const ViewerOptions& options) {
	SDL_Window* window        = openedSdlWindow(options);
	const InstanceInput input = {
		.extensions = windowInstanceExtensions(),
		.validate   = options.validate,
	};
	const Instance instance    = openedInstance(input);
	const VkSurfaceKHR surface = createdSurface(window, instance);
	const Device device        = openedDevice(instance, surface);
	std::printf("gpu: %s\n", device.properties.deviceName);
	return WindowView {
		.window   = window,
		.instance = instance,
		.surface  = surface,
		.device   = device,
		.frame    = createdTestFrame(device, options.width, options.height),
		.timing   = createdTiming(device, std::uint32_t(testFramePasses().size())),
	};
}

void closeWindowView(const WindowView& view) {
	destroyTiming(view.device, view.timing);
	destroyTestFrame(view.device, view.frame);
	closeDevice(view.device);
	SDL_Vulkan_DestroySurface(view.instance.instance, view.surface, nullptr);
	closeInstance(view.instance);
	SDL_DestroyWindow(view.window);
	SDL_Quit();
}

bool endsView(const SDL_Event& event) {
	return event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE);
}

WindowEvents polledEvents() {
	WindowEvents events = {
		.quit    = false,
		.resized = false,
	};
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		events.quit    = events.quit || endsView(event);
		events.resized = events.resized || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
	}
	return events;
}

VkExtent2D windowPixels(SDL_Window* window) {
	int width  = 0;
	int height = 0;
	SDL_GetWindowSizeInPixels(window, &width, &height);
	return { std::uint32_t(width), std::uint32_t(height) };
}

void drawIntoSwapchain(const WindowView& view, const Swapchain& swapchain, std::uint32_t index) {
	const VkCommandBuffer commands = begunCommands(view.device);
	const SwapchainBlit blit       = {
		.index = index,
		.shown = view.frame.present.shown,
	};
	const Submission submission = {
		.wait   = swapchain.acquired,
		.signal = swapchain.rendered[index],
	};
	recordTestFrame(commands, view.frame, view.timing);
	recordSwapchainBlit(commands, swapchain, blit);
	submitAndWait(view.device, submission);
}

VkResult queuedPresent(const Device& device, const Swapchain& swapchain, std::uint32_t index) {
	const VkPresentInfoKHR present = {
		.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
		.pNext              = nullptr,
		.waitSemaphoreCount = 1,
		.pWaitSemaphores    = &swapchain.rendered[index],
		.swapchainCount     = 1,
		.pSwapchains        = &swapchain.swapchain,
		.pImageIndices      = &index,
		.pResults           = nullptr,
	};
	return vkQueuePresentKHR(device.queue, &present);
}

bool presentedFrame(const WindowView& view, const Swapchain& swapchain) {
	std::uint32_t index     = 0;
	const VkResult acquired = vkAcquireNextImageKHR(view.device.logical, swapchain.swapchain, acquireTimeout, swapchain.acquired, VK_NULL_HANDLE, &index);
	if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
		return false;
	}
	if (acquired != VK_SUBOPTIMAL_KHR) {
		checkedVulkan(acquired, "vkAcquireNextImageKHR");
	}
	drawIntoSwapchain(view, swapchain, index);
	const VkResult presented = queuedPresent(view.device, swapchain, index);
	if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
		return false;
	}
	checkedVulkan(presented, "vkQueuePresentKHR");
	return acquired != VK_SUBOPTIMAL_KHR;
}

WindowLoop drawnStep(const WindowView& view, const WindowLoop& loop) {
	if ((SDL_GetWindowFlags(view.window) & SDL_WINDOW_MINIMIZED) != 0) {
		return loop;
	}
	if (!loop.resized && presentedFrame(view, loop.swapchain)) {
		return WindowLoop {
			.swapchain = loop.swapchain,
			.resized   = false,
			.presented = loop.presented + 1,
		};
	}
	destroySwapchain(view.device, loop.swapchain);
	return WindowLoop {
		.swapchain = createdSwapchain(view.device, view.surface, windowPixels(view.window)),
		.resized   = false,
		.presented = loop.presented,
	};
}

bool timeIsUp(const ViewerOptions& options, Clock::time_point started) {
	return options.seconds > 0 && Clock::now() - started > std::chrono::duration<double>(options.seconds);
}

void printPassTimes(const WindowView& view) {
	const std::vector<std::string> names = testFramePasses();
	const std::vector<double> times      = passTimes(view.device, view.timing);
	std::printf("last frame:");
	for (std::size_t pass = 0; pass < names.size(); ++pass) {
		std::printf(" %s %.3f ms", names[pass].c_str(), times[pass]);
	}
	std::printf("\n");
}

void printWindowSummary(const WindowView& view, const WindowLoop& loop, Clock::time_point started) {
	const double seconds = std::chrono::duration<double>(Clock::now() - started).count();
	std::printf("window: %d frames in %.1f s, swapchain %ux%u\n", loop.presented, seconds, loop.swapchain.extent.width, loop.swapchain.extent.height);
	if (loop.presented > 0) {
		printPassTimes(view);
	}
}

void runWindowLoop(const WindowView& view, const ViewerOptions& options) {
	const Clock::time_point started = Clock::now();
	Clock::time_point nextFrame     = started;
	WindowLoop loop                 = {
		.swapchain = createdSwapchain(view.device, view.surface, windowPixels(view.window)),
		.resized   = false,
		.presented = 0,
	};
	for (WindowEvents events = polledEvents(); !events.quit && !timeIsUp(options, started); events = polledEvents()) {
		loop.resized = loop.resized || events.resized;
		std::this_thread::sleep_until(nextFrame);
		nextFrame = std::max(nextFrame + frameInterval, Clock::now());
		loop      = drawnStep(view, loop);
	}
	printWindowSummary(view, loop, started);
	destroySwapchain(view.device, loop.swapchain);
}

void viewInWindow(const ViewerOptions& options) {
	const WindowView view = openedWindowView(options);
	runWindowLoop(view, options);
	closeWindowView(view);
}

}
