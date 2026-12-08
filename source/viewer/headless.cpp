#include "viewer/headless.h"
#include "shared/image.h"
#include "viewer/clip.h"
#include "viewer/device.h"
#include "viewer/memory.h"
#include "viewer/scene_view.h"
#include "viewer/test_pattern.h"
#include "viewer/timing.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace kodanuki::viewer {

using Clock = std::chrono::steady_clock;

constexpr int mostWaitRounds          = 200;
constexpr double headlessRate         = 30;
constexpr std::uint32_t patternWidth  = 960;
constexpr std::uint32_t patternHeight = 600;

struct HeadlessView {
	Instance instance;
	Device device;
	TestFrame frame;
	Timing timing;
	Buffer readback;
};

struct FrameMeasure {
	std::vector<double> passMilliseconds;
	double wallMilliseconds;
};

struct SceneRun {
	const ViewerOptions& options;
	SceneView& view;
	const Buffer& readback;
};

static Instance headlessInstance(const ViewerOptions& options) {
	const InstanceInput input = {
		.extensions = {},
		.validate   = options.validate,
	};
	return openedInstance(input);
}

static Device headlessDevice(const Instance& instance) {
	const Device device = openedDevice(instance, VK_NULL_HANDLE);
	std::printf("gpu: %s\n", device.properties.deviceName);
	return device;
}

static Buffer readbackBuffer(const Device& device, VkExtent2D size) {
	return createdHostBuffer(device, VkDeviceSize(size.width) * size.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
}

static VkExtent2D patternSize(const ViewerOptions& options) {
	return options.width > 0 ? VkExtent2D { options.width, options.height } : VkExtent2D { patternWidth, patternHeight };
}

static HeadlessView openedHeadlessView(const ViewerOptions& options) {
	const Instance instance = headlessInstance(options);
	const Device device     = headlessDevice(instance);
	const VkExtent2D size   = patternSize(options);
	return HeadlessView {
		.instance = instance,
		.device   = device,
		.frame    = createdTestFrame(device, size.width, size.height),
		.timing   = createdTiming(device, std::uint32_t(testFramePasses().size())),
		.readback = readbackBuffer(device, size),
	};
}

static void closeHeadlessView(const HeadlessView& view) {
	destroyBuffer(view.device, view.readback);
	destroyTiming(view.device, view.timing);
	destroyTestFrame(view.device, view.frame);
	closeDevice(view.device);
	closeInstance(view.instance);
}

static FrameMeasure drawnHeadlessFrame(const HeadlessView& view) {
	const Clock::time_point started = Clock::now();
	const VkCommandBuffer commands  = begunCommands(view.device);
	recordTestFrame(commands, view.frame, view.timing);
	recordReadback(commands, view.frame.present.shown, view.readback);
	submitAndWait(view.device, plainSubmission());
	return FrameMeasure {
		.passMilliseconds = passTimes(view.device, view.timing),
		.wallMilliseconds = millisecondsSince(started),
	};
}

static Report emptyReport(const std::vector<std::string>& passes, VkExtent2D size) {
	return Report {
		.passes            = passes,
		.passMilliseconds  = {},
		.frameMilliseconds = {},
		.asks              = {},
		.standIns          = {},
		.heldForwards      = {},
		.pixels            = std::uint64_t(size.width) * size.height,
	};
}

static Report measuredFrames(const HeadlessView& view, const ViewerOptions& options) {
	Report report = emptyReport(testFramePasses(), patternSize(options));
	for (int frame = 0; frame < options.frames; ++frame) {
		const FrameMeasure measured = drawnHeadlessFrame(view);
		report.passMilliseconds.push_back(measured.passMilliseconds);
		report.frameMilliseconds.push_back(measured.wallMilliseconds);
	}
	return report;
}

static void writtenOutputs(const ViewerOptions& options, const Report& report, const Image& shown) {
	writeUngradedPpm(shown, options.out);
	std::printf("headless: wrote %s (%dx%d)\n", options.out.c_str(), shown.width, shown.height);
	if (!options.report.empty()) {
		writeReport(report, options.report);
	}
}

static void drawPatternHeadless(const ViewerOptions& options) {
	const HeadlessView view = openedHeadlessView(options);
	const Report report     = measuredFrames(view, options);
	writtenOutputs(options, report, readBackImage(view.readback, patternSize(options)));
	closeHeadlessView(view);
}

static double headlessTime(const SceneRun& run, int frame) {
	const Playback playback = startedPlayback(run.options.time.value_or(0), run.options.time.has_value());
	const PlayInput played  = {
		.pause   = false,
		.step    = 0,
		.seconds = frame / headlessRate,
	};
	return frameTime(playedOn(playback, played, run.view.scene.clip), run.view.scene.clip);
}

static void drawnSceneFrame(const SceneRun& run, const TreeStep& step, bool last) {
	SceneView& view = run.view;
	const std::lock_guard drawing(view.link->drawing);
	const VkCommandBuffer commands = begunCommands(view.device);
	recordScene(commands, view, shownCamera(view, step), run.options.view);
	if (last) {
		recordReadback(commands, view.passes.images.shown, run.readback);
	}
	submitAndWait(view.device, plainSubmission());
}

static bool settledRound(const SceneRun& run, int round) {
	const AskedNodes after = readAsks(run.view.buffers, run.view.options.near);
	if (after.count == 0) {
		return true;
	}
	queueAsks(*run.view.link, after);
	waitForBuilds(*run.view.link);
	if (round % 10 == 9) {
		std::printf("headless: round %d, %u asked\n", round + 1, after.count);
	}
	return false;
}

static void drawnSceneRounds(const SceneRun& run, int frame) {
	const TreeStep step = {
		.flown  = std::nullopt,
		.time   = headlessTime(run, frame),
		.forced = run.options.wait || (run.view.scene.timed && !run.options.paced),
	};
	const bool last = frame + 1 == run.options.frames;
	for (int round = 0; round < (run.options.wait ? mostWaitRounds : 1); ++round) {
		steppedTree(run.view, step);
		drawnSceneFrame(run, step, last);
		if (!run.options.wait || settledRound(run, round)) {
			return;
		}
	}
}

static void pacedStart(const SceneRun& run, Clock::time_point began, int frame) {
	if (run.options.paced) {
		std::this_thread::sleep_until(began + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(frame / headlessRate)));
	}
}

static void countedFrame(const SceneRun& run, Report& report) {
	const AskedNodes left = readAsks(run.view.buffers, run.view.options.near);
	report.asks.push_back(left.count);
	report.standIns.push_back(left.standIns);
	report.heldForwards.push_back(std::uint32_t(run.view.maintenance.heldForwards));
}

static Report measuredSceneFrames(const SceneRun& run) {
	Report report                 = emptyReport(runningPassNames(run.view.passes), run.view.size);
	const Clock::time_point began = Clock::now();
	for (int frame = 0; frame < run.options.frames; ++frame) {
		pacedStart(run, began, frame);
		const Clock::time_point started = Clock::now();
		drawnSceneRounds(run, frame);
		report.passMilliseconds.push_back(passTimes(run.view.device, run.view.timing));
		report.frameMilliseconds.push_back(millisecondsSince(started));
		countedFrame(run, report);
	}
	finishMaintenance(run.view);
	droppedQueue(*run.view.link);
	waitForBuilds(*run.view.link);
	return report;
}

static double meanCount(const std::vector<std::uint32_t>& counts) {
	double sum = 0;
	for (const std::uint32_t count : counts) {
		sum += double(count);
	}
	return counts.empty() ? 0 : sum / double(counts.size());
}

static void printSceneSummary(const SceneView& view, const Report& report) {
	std::vector<double> gpu;
	for (const std::vector<double>& frame : report.passMilliseconds) {
		gpu.push_back(sumOf(frame));
	}
	std::printf("headless: %zu frames, gpu p50 %.2f ms, wall p50 %.2f ms, first frame %.2f s, stand-ins %.0f pixels a frame\n", report.frameMilliseconds.size(), medianOf(gpu), medianOf(report.frameMilliseconds), report.frameMilliseconds[0] / 1000, meanCount(report.standIns));
	printTreeSummary(view);
}

static void drawSceneHeadless(const ViewerOptions& options) {
	const Instance instance         = headlessInstance(options);
	const Device device             = headlessDevice(instance);
	const Clock::time_point opening = Clock::now();
	std::unique_ptr<SceneView> view = openedSceneView(device, options);
	const Buffer readback           = readbackBuffer(device, view->size);
	std::printf("link: %s opened in %.2f s\n", view->name.c_str(), millisecondsSince(opening) / 1000);
	const SceneRun run = {
		.options  = options,
		.view     = *view,
		.readback = readback,
	};
	const Report report = measuredSceneFrames(run);
	writtenOutputs(options, report, readBackImage(readback, view->size));
	printSceneSummary(*view, report);
	destroyBuffer(device, readback);
	closeSceneView(*view);
	closeDevice(device);
	closeInstance(instance);
}

void drawHeadless(const ViewerOptions& options) {
	if (options.scene.empty()) {
		drawPatternHeadless(options);
		return;
	}
	drawSceneHeadless(options);
}

}
