#include "viewer/window.h"
#include "shared/image.h"
#include "viewer/clip.h"
#include "viewer/device.h"
#include "viewer/fly.h"
#include "viewer/input.h"
#include "viewer/scene_view.h"
#include "viewer/swapchain.h"
#include "viewer/test_pattern.h"
#include "viewer/timing.h"
#include "viewer/watch.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace kodanuki::viewer {

using Clock = std::chrono::steady_clock;

struct WindowView {
	SDL_Window* window;
	Instance instance;
	VkSurfaceKHR surface;
	Device device;
};

struct WindowLoop {
	Swapchain swapchain;
	bool resized;
	int presented;
};

struct FrameDraw {
	const StorageImage& shown;
	std::function<void(VkCommandBuffer)> record;
};

struct AcquiredImage {
	const Swapchain& swapchain;
	std::uint32_t index;
};

struct Flight {
	Fly fly;
	bool flying;
};

struct SceneWindow {
	Playback playback;
	Flight flight;
	Watch watch;
	FrameView shown;
	Camera camera;
	AskedNodes asks;
	std::vector<double> gpu;
	std::vector<double> walls;
	Clock::time_point titled;
};

struct SceneFrame {
	const WindowView& view;
	SceneView& scene;
};

struct SceneStep {
	WindowLoop loop;
	SceneWindow state;
};

struct WindowTick {
	const WindowInput& input;
	double seconds;
};

constexpr std::chrono::microseconds frameInterval { 1'000'000 / 30 };
constexpr std::chrono::milliseconds titleInterval { 500 };
constexpr std::uint64_t acquireTimeout = 1'000'000'000ull;
constexpr std::uint32_t patternWidth   = 960;
constexpr std::uint32_t patternHeight  = 600;
constexpr std::size_t recentFrames     = 15;

static void exitWithSdlError(const char* what) {
	std::fprintf(stderr, "kodanuki_view: %s: %s\n", what, SDL_GetError());
	std::exit(1);
}

static void checkedSdl(bool succeeded, const char* what) {
	if (!succeeded) {
		exitWithSdlError(what);
	}
}

static std::vector<const char*> windowInstanceExtensions() {
	Uint32 count             = 0;
	const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
	if (names == nullptr) {
		exitWithSdlError("cannot name Vulkan's instance extensions");
	}
	return std::vector<const char*>(names, names + count);
}

static int pointsOf(std::uint32_t pixels, float density) {
	return int(std::lround(double(pixels) / double(density)));
}

static void sizedInPixels(SDL_Window* window, VkExtent2D size) {
	const float found   = SDL_GetWindowPixelDensity(window);
	const float density = found > 0 ? found : 1;
	SDL_SetWindowSize(window, pointsOf(size.width, density), pointsOf(size.height, density));
}

static SDL_Window* openedSdlWindow(VkExtent2D size) {
	checkedSdl(SDL_Init(SDL_INIT_VIDEO), "cannot start SDL");
	SDL_Window* window = SDL_CreateWindow("kodanuki_view", int(size.width), int(size.height), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
	if (window == nullptr) {
		exitWithSdlError("cannot open a window");
	}
	sizedInPixels(window, size);
	return window;
}

static VkSurfaceKHR createdSurface(SDL_Window* window, const Instance& instance) {
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	checkedSdl(SDL_Vulkan_CreateSurface(window, instance.instance, nullptr, &surface), "cannot create a Vulkan surface");
	return surface;
}

static WindowView openedWindowView(const ViewerOptions& options, VkExtent2D size) {
	SDL_Window* window        = openedSdlWindow(size);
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
	};
}

static void closeWindowView(const WindowView& view) {
	closeDevice(view.device);
	SDL_Vulkan_DestroySurface(view.instance.instance, view.surface, nullptr);
	closeInstance(view.instance);
	SDL_DestroyWindow(view.window);
	SDL_Quit();
}

static VkExtent2D windowPixels(SDL_Window* window) {
	int width  = 0;
	int height = 0;
	SDL_GetWindowSizeInPixels(window, &width, &height);
	return { std::uint32_t(width), std::uint32_t(height) };
}

static void drawIntoSwapchain(const WindowView& view, const AcquiredImage& acquired, const FrameDraw& draw) {
	const VkCommandBuffer commands = begunCommands(view.device);
	const SwapchainBlit blit       = {
		.index = acquired.index,
		.shown = draw.shown,
	};
	const Submission submission = {
		.wait   = acquired.swapchain.acquired,
		.signal = acquired.swapchain.rendered[acquired.index],
	};
	draw.record(commands);
	recordSwapchainBlit(commands, acquired.swapchain, blit);
	submitAndWait(view.device, submission);
}

static VkResult queuedPresent(const Device& device, const AcquiredImage& image) {
	const VkPresentInfoKHR present = {
		.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
		.pNext              = nullptr,
		.waitSemaphoreCount = 1,
		.pWaitSemaphores    = &image.swapchain.rendered[image.index],
		.swapchainCount     = 1,
		.pSwapchains        = &image.swapchain.swapchain,
		.pImageIndices      = &image.index,
		.pResults           = nullptr,
	};
	return vkQueuePresentKHR(device.queue, &present);
}

static bool presentedFrame(const WindowView& view, const Swapchain& swapchain, const FrameDraw& draw) {
	std::uint32_t index     = 0;
	const VkResult acquired = vkAcquireNextImageKHR(view.device.logical, swapchain.swapchain, acquireTimeout, swapchain.acquired, VK_NULL_HANDLE, &index);
	if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
		return false;
	}
	if (acquired != VK_SUBOPTIMAL_KHR) {
		checkedVulkan(acquired, "vkAcquireNextImageKHR");
	}
	const AcquiredImage image = {
		.swapchain = swapchain,
		.index     = index,
	};
	drawIntoSwapchain(view, image, draw);
	const VkResult presented = queuedPresent(view.device, image);
	if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
		return false;
	}
	checkedVulkan(presented, "vkQueuePresentKHR");
	return acquired != VK_SUBOPTIMAL_KHR;
}

static WindowLoop drawnStep(const WindowView& view, const WindowLoop& loop, const FrameDraw& draw) {
	if ((SDL_GetWindowFlags(view.window) & SDL_WINDOW_MINIMIZED) != 0) {
		return loop;
	}
	if (!loop.resized && presentedFrame(view, loop.swapchain, draw)) {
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

static bool timeIsUp(const ViewerOptions& options, Clock::time_point started) {
	return options.seconds > 0 && Clock::now() - started > std::chrono::duration<double>(options.seconds);
}

static void printPassTimes(const Device& device, const Timing& timing, const std::vector<std::string>& names) {
	const std::vector<double> times = passTimes(device, timing);
	std::printf("last frame:");
	for (std::size_t pass = 0; pass < names.size(); ++pass) {
		std::printf(" %s %.3f ms", names[pass].c_str(), times[pass]);
	}
	std::printf("\n");
}

static void printWindowSummary(const WindowLoop& loop, Clock::time_point started) {
	const double seconds = std::chrono::duration<double>(Clock::now() - started).count();
	std::printf("window: %d frames in %.1f s, swapchain %ux%u\n", loop.presented, seconds, loop.swapchain.extent.width, loop.swapchain.extent.height);
}

static WindowLoop freshLoop(const WindowView& view) {
	return WindowLoop {
		.swapchain = createdSwapchain(view.device, view.surface, windowPixels(view.window)),
		.resized   = false,
		.presented = 0,
	};
}

static void pacedFrame(Clock::time_point& next) {
	std::this_thread::sleep_until(next);
	next = std::max(next + frameInterval, Clock::now());
}

static void runPatternLoop(const WindowView& view, const ViewerOptions& options, VkExtent2D size) {
	const TestFrame frame = createdTestFrame(view.device, size.width, size.height);
	const Timing timing   = createdTiming(view.device, std::uint32_t(testFramePasses().size()));
	const FrameDraw draw  = {
		.shown  = frame.present.shown,
		.record = [&](VkCommandBuffer commands) {
			recordTestFrame(commands, frame, timing);
		},
	};
	const Clock::time_point started = Clock::now();
	Clock::time_point next          = started;
	WindowLoop loop                 = freshLoop(view);
	for (WindowInput input = polledInput(view.window); !input.closed && !timeIsUp(options, started); input = polledInput(view.window)) {
		loop.resized = loop.resized || input.resized;
		pacedFrame(next);
		loop = drawnStep(view, loop, draw);
	}
	printWindowSummary(loop, started);
	if (loop.presented > 0) {
		printPassTimes(view.device, timing, testFramePasses());
	}
	destroySwapchain(view.device, loop.swapchain);
	destroyTiming(view.device, timing);
	destroyTestFrame(view.device, frame);
}

static Flight flownBy(const Flight& before, const WindowTick& tick, const Camera& shown) {
	const Flight landed = {
		.fly    = before.fly,
		.flying = false,
	};
	const Flight& flight = tick.input.landed ? landed : before;
	if (!steers(tick.input.steering)) {
		return flight;
	}
	const Fly from = flight.flying ? flight.fly : startedFly(shown);
	return Flight {
		.fly    = flown(from, tick.input.steering, tick.seconds),
		.flying = true,
	};
}

static SceneWindow startedSceneWindow(const SceneView& scene, const ViewerOptions& options) {
	const Clock::time_point now = Clock::now();
	return SceneWindow {
		.playback = startedPlayback(options.time.value_or(0), options.time.has_value()),
		.flight   = Flight {
			.fly    = startedFly(scene.scene.camera),
			.flying = false,
		},
		.watch  = startedWatch(options.scene, now),
		.shown  = options.view,
		.camera = scene.scene.camera,
		.asks   = AskedNodes {
			.count    = 0,
			.standIns = 0,
			.nodes    = {},
			.near     = 0,
		},
		.gpu    = {},
		.walls  = {},
		.titled = now,
	};
}

static FrameView toggledView(FrameView shown, const std::optional<FrameView>& chosen) {
	if (!chosen.has_value()) {
		return shown;
	}
	return *chosen == shown ? FrameView::Shaded : *chosen;
}

static SceneWindow steeredWindow(const SceneWindow& state, const WindowTick& tick, const SceneFrame& frame) {
	const PlayInput play = {
		.pause   = tick.input.pause,
		.step    = tick.input.step,
		.seconds = tick.seconds,
	};
	SceneWindow steered = state;
	steered.playback    = playedOn(state.playback, play, frame.scene.scene.clip);
	steered.flight      = flownBy(state.flight, tick, tick.input.landed ? frame.scene.scene.camera : state.camera);
	steered.watch       = watchedOn(state.watch, frame.scene.link->path, Clock::now());
	steered.shown       = toggledView(state.shown, tick.input.view);
	return steered;
}

static double recentMedian(const std::vector<double>& values) {
	std::vector<double> recent(values.end() - std::ptrdiff_t(std::min(values.size(), recentFrames)), values.end());
	if (recent.empty()) {
		return 0;
	}
	std::sort(recent.begin(), recent.end());
	return recent[recent.size() / 2];
}

static std::string windowTitle(const SceneWindow& state, const SceneView& scene) {
	if (!scene.scene.error.empty()) {
		return scene.name + " · " + scene.scene.error;
	}
	const double wall = recentMedian(state.walls);
	char text[256];
	std::snprintf(text, sizeof(text), " · t %.2f s · gpu %.1f ms · %.0f fps · asks %u · stand-ins %u · nodes %zu%s%s", state.playback.at, recentMedian(state.gpu), wall > 0 ? 1000.0 / wall : 0.0, state.asks.count, state.asks.standIns, scene.link->built->tree.nodes.size(), state.flight.flying ? " · flying" : "", state.playback.paused && scene.scene.clip.duration > 0 ? " · paused" : "");
	return scene.name + text;
}

static SceneWindow titledWindow(const SceneWindow& state, const SceneFrame& frame) {
	const Clock::time_point now = Clock::now();
	if (now - state.titled < titleInterval) {
		return state;
	}
	SceneWindow titled = state;
	titled.titled      = now;
	SDL_SetWindowTitle(frame.view.window, windowTitle(state, frame.scene).c_str());
	return titled;
}

static FrameDraw sceneDraw(const SceneFrame& frame, const SceneWindow& state) {
	return FrameDraw {
		.shown  = frame.scene.passes.images.shown,
		.record = [&frame, camera = state.camera, shown = state.shown](VkCommandBuffer commands) {
			recordScene(commands, frame.scene, camera, shown);
		},
	};
}

static std::vector<double> recentWith(const std::vector<double>& values, double value) {
	std::vector<double> recent(values.end() - std::ptrdiff_t(std::min(values.size(), recentFrames - 1)), values.end());
	recent.push_back(value);
	return recent;
}

static SceneWindow measuredFrame(const SceneWindow& state, const SceneFrame& frame, double seconds) {
	SceneWindow measured            = state;
	const std::vector<double> times = passTimes(frame.scene.device, frame.scene.timing);
	measured.gpu                    = recentWith(state.gpu, sumOf(times));
	measured.walls                  = recentWith(state.walls, seconds * 1000);
	return measured;
}

static std::optional<Camera> flownCamera(const Flight& flight) {
	if (!flight.flying) {
		return std::nullopt;
	}
	return flight.fly.camera;
}

static SceneStep drawnSceneStep(const SceneFrame& frame, const SceneStep& before, const WindowTick& tick) {
	SceneWindow state                    = steeredWindow(before.state, tick, frame);
	frame.scene.maintenance.reloadWanted = frame.scene.maintenance.reloadWanted || tick.input.reload || state.watch.changed;
	frame.scene.history                  = tick.input.landed ? freshHistory() : frame.scene.history;
	const TreeStep step                  = {
		.flown  = flownCamera(state.flight),
		.time   = frameTime(state.playback, frame.scene.scene.clip),
		.forced = false,
	};
	state.asks          = steppedTree(frame.scene, step);
	state.camera        = shownCamera(frame.scene, step);
	WindowLoop loop     = before.loop;
	loop.resized        = loop.resized || tick.input.resized;
	const int presented = loop.presented;
	{
		const std::lock_guard drawing(frame.scene.link->drawing);
		if (tick.input.resized) {
			resizeSceneView(frame.scene, windowPixels(frame.view.window));
		}
		loop = drawnStep(frame.view, loop, sceneDraw(frame, state));
	}
	state = loop.presented > presented ? measuredFrame(state, frame, tick.seconds) : state;
	return SceneStep {
		.loop  = loop,
		.state = titledWindow(state, frame),
	};
}

static void writtenScreenshot(const SceneFrame& frame, const ViewerOptions& options) {
	const SceneView& scene         = frame.scene;
	const Buffer readback          = createdHostBuffer(scene.device, VkDeviceSize(scene.size.width) * scene.size.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
	const VkCommandBuffer commands = begunCommands(scene.device);
	recordReadback(commands, scene.passes.images.shown, readback);
	submitAndWait(scene.device, plainSubmission());
	writeUngradedPpm(readBackImage(readback, scene.size), options.out);
	destroyBuffer(scene.device, readback);
	std::printf("window: wrote %s (the last frame shown)\n", options.out.c_str());
}

static SceneStep ranSceneSteps(const SceneFrame& frame, const ViewerOptions& options) {
	const Clock::time_point started = Clock::now();
	Clock::time_point next          = started;
	Clock::time_point last          = started;
	SceneStep step                  = {
		.loop  = freshLoop(frame.view),
		.state = startedSceneWindow(frame.scene, options),
	};
	for (WindowInput input = polledInput(frame.view.window); !input.closed && !timeIsUp(options, started); input = polledInput(frame.view.window)) {
		pacedFrame(next);
		const Clock::time_point now = Clock::now();
		const WindowTick tick       = {
			.input   = input,
			.seconds = std::chrono::duration<double>(now - last).count(),
		};
		step = drawnSceneStep(frame, step, tick);
		last = now;
	}
	printWindowSummary(step.loop, started);
	return step;
}

static void runSceneLoop(const WindowView& view, SceneView& scene, const ViewerOptions& options) {
	const SceneFrame frame = {
		.view  = view,
		.scene = scene,
	};
	const SceneStep step = ranSceneSteps(frame, options);
	finishMaintenance(scene);
	droppedQueue(*scene.link);
	waitForBuilds(*scene.link);
	if (step.loop.presented > 0) {
		printPassTimes(view.device, scene.timing, runningPassNames(scene.passes));
	}
	if (step.loop.presented > 0 && !options.out.empty()) {
		writtenScreenshot(frame, options);
	}
	printTreeSummary(scene);
	destroySwapchain(view.device, step.loop.swapchain);
}

static void viewSceneInWindow(const ViewerOptions& options) {
	const VkExtent2D opening = {
		std::max(options.width, patternWidth),
		std::max(options.height, patternHeight),
	};
	const WindowView view            = openedWindowView(options, opening);
	std::unique_ptr<SceneView> scene = openedSceneView(view.device, options);
	sizedInPixels(view.window, scene->size);
	SDL_SetWindowTitle(view.window, (scene->name + " · building the tree").c_str());
	runSceneLoop(view, *scene, options);
	closeSceneView(*scene);
	closeWindowView(view);
}

void viewInWindow(const ViewerOptions& options) {
	if (!options.scene.empty()) {
		viewSceneInWindow(options);
		return;
	}
	const VkExtent2D size = {
		options.width > 0 ? options.width : patternWidth,
		options.height > 0 ? options.height : patternHeight,
	};
	const WindowView view = openedWindowView(options, size);
	runPatternLoop(view, options, size);
	closeWindowView(view);
}

}
