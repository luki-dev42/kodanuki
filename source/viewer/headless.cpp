#include "viewer/headless.h"
#include "shared/image.h"
#include "viewer/device.h"
#include "viewer/memory.h"
#include "viewer/test_pattern.h"
#include "viewer/timing.h"

#include <chrono>
#include <cstdio>
#include <vector>

namespace kodanuki::viewer {

using Clock = std::chrono::steady_clock;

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

HeadlessView openedHeadlessView(const ViewerOptions& options) {
	const InstanceInput input = {
		.extensions = {},
		.validate   = options.validate,
	};
	const Instance instance = openedInstance(input);
	const Device device     = openedDevice(instance, VK_NULL_HANDLE);
	std::printf("gpu: %s\n", device.properties.deviceName);
	const VkDeviceSize bytes = VkDeviceSize(options.width) * options.height * 4;
	return HeadlessView {
		.instance = instance,
		.device   = device,
		.frame    = createdTestFrame(device, options.width, options.height),
		.timing   = createdTiming(device, std::uint32_t(testFramePasses().size())),
		.readback = createdHostBuffer(device, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT),
	};
}

void closeHeadlessView(const HeadlessView& view) {
	destroyBuffer(view.device, view.readback);
	destroyTiming(view.device, view.timing);
	destroyTestFrame(view.device, view.frame);
	closeDevice(view.device);
	closeInstance(view.instance);
}

FrameMeasure drawnHeadlessFrame(const HeadlessView& view) {
	const Clock::time_point started = Clock::now();
	const VkCommandBuffer commands  = begunCommands(view.device);
	recordTestFrame(commands, view.frame, view.timing);
	recordReadback(commands, view.frame.present.shown, view.readback);
	submitAndWait(view.device, plainSubmission());
	return FrameMeasure {
		.passMilliseconds = passTimes(view.device, view.timing),
		.wallMilliseconds = std::chrono::duration<double, std::milli>(Clock::now() - started).count(),
	};
}

Report measuredFrames(const HeadlessView& view, const ViewerOptions& options) {
	Report report = {
		.passes            = testFramePasses(),
		.passMilliseconds  = {},
		.frameMilliseconds = {},
		.pixels            = std::uint64_t(options.width) * options.height,
	};
	for (int frame = 0; frame < options.frames; ++frame) {
		const FrameMeasure measured = drawnHeadlessFrame(view);
		report.passMilliseconds.push_back(measured.passMilliseconds);
		report.frameMilliseconds.push_back(measured.wallMilliseconds);
	}
	return report;
}

Image shownReadBack(const HeadlessView& view) {
	Image image               = blankImage(int(view.frame.present.shown.shape.width), int(view.frame.present.shown.shape.height));
	const unsigned char* rgba = static_cast<const unsigned char*>(view.readback.mapped);
	for (std::size_t i = 0; i < image.rgb.size(); ++i) {
		image.rgb[i] = float(rgba[4 * (i / 3) + i % 3]) / 255.0f;
	}
	return image;
}

void drawHeadless(const ViewerOptions& options) {
	const HeadlessView view = openedHeadlessView(options);
	const Report report     = measuredFrames(view, options);
	writeUngradedPpm(shownReadBack(view), options.out);
	std::printf("headless: wrote %s (%ux%u)\n", options.out.c_str(), options.width, options.height);
	if (!options.report.empty()) {
		writeReport(report, options.report);
	}
	closeHeadlessView(view);
}

}
