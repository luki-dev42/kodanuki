#include "view.h"
#include "viewer/builders.h"
#include "viewer/device.h"
#include "viewer/maintenance.h"
#include "viewer/options.h"
#include "viewer/upload.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace kodanuki::viewer {

void checkAsks();
void checkGlass();
void checkLamps();
void checkClip();
void checkLoaded();
void checkLoading();
void checkSettling();

constexpr int mostTestRounds = 200;

static int& viewFailures() {
	static int count = 0;
	return count;
}

static Instance testInstance() {
	const InstanceInput input = {
		.extensions = {},
		.validate   = false,
	};
	return openedInstance(input);
}

static const Device& testDevice() {
	static const Instance instance = testInstance();
	static const Device device     = openedDevice(instance, VK_NULL_HANDLE);
	return device;
}

static const char* sourceFile(const std::source_location& location) {
	const char* slash = std::strrchr(location.file_name(), '/');
	return slash ? slash + 1 : location.file_name();
}

void expect(bool passed, const std::string& what, std::source_location location) {
	if (!passed) {
		std::printf("FAIL %s:%u: %s\n", sourceFile(location), unsigned(location.line()), what.c_str());
		viewFailures() += 1;
	}
}

std::string writtenScene(const std::string& name, const std::string& text) {
	const char* directory  = std::getenv("TMPDIR");
	const std::string path = std::string(directory ? directory : "/tmp") + "/kodanuki_view_" + name + ".sdf";
	std::ofstream(path) << "import \"" << std::filesystem::absolute("scenes/standard.sdf").string() << "\";\n\n"
						<< text;
	return path;
}

static ViewerOptions testViewerOptions(const std::string& path, const std::vector<std::string>& flags) {
	std::vector<std::string> words = { "kodanuki_view_tests", path, "--size", "320", "200", "--threads", "4", "--builders", "3", "--reserve", "256" };
	words.insert(words.end(), flags.begin(), flags.end());
	std::vector<char*> values;
	for (std::string& word : words) {
		values.push_back(word.data());
	}
	const CommandLine arguments = {
		.count  = int(values.size()),
		.values = values.data(),
	};
	return viewerOptions(arguments);
}

ShownScene shownScene(const std::string& path, const std::vector<std::string>& flags) {
	std::unique_ptr<SceneView> view = openedSceneView(testDevice(), testViewerOptions(path, flags));
	const Buffer readback           = createdHostBuffer(testDevice(), VkDeviceSize(view->size.width) * view->size.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
	return ShownScene {
		.view     = std::move(view),
		.readback = readback,
	};
}

static void recordedTestFrame(ShownScene& shown, const TreeStep& step) {
	SceneView& view                = *shown.view;
	const VkCommandBuffer commands = begunCommands(view.device);
	recordScene(commands, view, shownCamera(view, step), view.options.view);
	recordReadback(commands, view.passes.images.shown, shown.readback);
	submitAndWait(view.device, plainSubmission());
}

static void settledTestFrame(ShownScene& shown, const TreeStep& step) {
	for (int round = 0; round < mostTestRounds; ++round) {
		steppedTree(*shown.view, step);
		recordedTestFrame(shown, step);
		const AskedNodes asked = readAsks(shown.view->buffers, shown.view->options.near);
		if (asked.count == 0) {
			return;
		}
		queueAsks(*shown.view->link, asked);
		waitForBuilds(*shown.view->link);
	}
}

Image drawnFrames(ShownScene& shown, const std::optional<Camera>& flown, int frames) {
	const TreeStep step = {
		.flown  = flown,
		.time   = 0,
		.forced = true,
	};
	for (int frame = 0; frame < frames; ++frame) {
		settledTestFrame(shown, step);
	}
	return readBackImage(shown.readback, shown.view->size);
}

Image playedFrame(ShownScene& shown, double time) {
	const TreeStep step = {
		.flown  = std::nullopt,
		.time   = time,
		.forced = false,
	};
	steppedTree(*shown.view, step);
	recordedTestFrame(shown, step);
	return readBackImage(shown.readback, shown.view->size);
}

Image loadingFrame(ShownScene& shown) {
	return playedFrame(shown, 0);
}

Camera sceneCamera(const ShownScene& shown) {
	const TreeStep step = {
		.flown  = std::nullopt,
		.time   = 0,
		.forced = false,
	};
	return shownCamera(*shown.view, step);
}

void closeShownScene(ShownScene& shown) {
	finishMaintenance(*shown.view);
	droppedQueue(*shown.view->link);
	waitForBuilds(*shown.view->link);
	destroyBuffer(testDevice(), shown.readback);
	closeSceneView(*shown.view);
}

Difference differenceOf(const Image& a, const Image& b, int threshold) {
	Difference difference = {
		.largest = 0,
		.changed = 0,
	};
	for (std::size_t i = 0; i < a.rgb.size(); i += 3) {
		int largest = 0;
		for (std::size_t c = i; c < i + 3; ++c) {
			largest = std::max(largest, int(std::lround(std::abs(a.rgb[c] - b.rgb[c]) * 255)));
		}
		difference.largest = std::max(difference.largest, largest);
		difference.changed += largest > threshold ? 1 : 0;
	}
	return difference;
}

static double linearShare(double share) {
	return share <= 0.04045 ? share / 12.92 : std::pow((share + 0.055) / 1.055, 2.4);
}

MeanColour linearMean(const Image& image, const PixelBox& box) {
	double sum[3] = { 0, 0, 0 };
	for (int y = box.top; y < box.top + box.height; ++y) {
		for (int x = box.left; x < box.left + box.width; ++x) {
			for (int c = 0; c < 3; ++c) {
				sum[c] += linearShare(image.rgb[3 * (std::size_t(y) * image.width + x) + c]);
			}
		}
	}
	const double count = double(box.width) * box.height;
	return MeanColour { sum[0] / count, sum[1] / count, sum[2] / count };
}

struct ViewStage {
	const char* name;
	void (*run)();
};

static std::vector<ViewStage> everyViewStage() {
	return {
		{ "asks", checkAsks },
		{ "settle", checkSettling },
		{ "glass", checkGlass },
		{ "lamps", checkLamps },
		{ "loading", checkLoading },
		{ "loaded", checkLoaded },
		{ "clip", checkClip },
	};
}

static bool viewStageNamed(const std::vector<std::string>& names, const std::string& name) {
	return names.empty() || std::find(names.begin(), names.end(), name) != names.end();
}

}

int main(int count, char** values) {
	using namespace kodanuki::viewer;
	std::setvbuf(stdout, nullptr, _IOLBF, 0);
	const std::vector<std::string> names(values + 1, values + count);
	for (const std::string& name : names) {
		const std::vector<ViewStage> stages = everyViewStage();
		if (std::none_of(stages.begin(), stages.end(), [&](const ViewStage& stage) {
				return name == stage.name;
			})) {
			std::printf("unknown stage %s\n", name.c_str());
			return 1;
		}
	}
	const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
	for (const ViewStage& stage : everyViewStage()) {
		if (viewStageNamed(names, stage.name)) {
			stage.run();
		}
	}
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	if (viewFailures() > 0) {
		std::printf("%d view checks failed (%.1f s)\n", viewFailures(), seconds);
		return 1;
	}
	std::printf("all view checks passed (%.1f s)\n", seconds);
	return 0;
}
