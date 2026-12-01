#include "viewer/options.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <system_error>
#include <thread>

namespace kodanuki::viewer {

const char* const viewerUsage = "usage: kodanuki_view [scene.sdf] [--size w h] [--time t] [--view shaded|steps|normals] [--shadows on|off] [--shadow-half on|off] [--specular on|off] [--upscale on|off] [--near metres] [--threads n] [--builders n] [--reserve megabytes] [--memory megabytes] [--seconds s] [--validate] [--headless --out image.ppm [--frames n] [--wait] [--report report.json]]\n";

constexpr int treeThreads = 3;

void exitWithUsage() {
	std::fputs(viewerUsage, stderr);
	std::exit(1);
}

int defaultBuilders() {
	return std::max(1, int(std::thread::hardware_concurrency()) - treeThreads);
}

ViewerOptions defaultViewerOptions() {
	return ViewerOptions {
		.scene      = "",
		.headless   = false,
		.out        = "",
		.report     = "",
		.width      = 0,
		.height     = 0,
		.frames     = 1,
		.seconds    = 0,
		.validate   = false,
		.wait       = false,
		.time       = std::nullopt,
		.view       = FrameView::Shaded,
		.shadows    = true,
		.shadowHalf = true,
		.specular   = true,
		.upscale    = true,
		.near       = 1000,
		.threads    = treeThreads,
		.builders   = defaultBuilders(),
		.reserve    = 768,
		.memory     = 0,
	};
}

std::string wordAfter(const CommandLine& arguments, int& i) {
	if (i + 1 >= arguments.count) {
		exitWithUsage();
	}
	++i;
	return arguments.values[i];
}

double numberAfter(const CommandLine& arguments, int& i) {
	const std::string word  = wordAfter(arguments, i);
	double number           = 0;
	const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), number);
	if (error != std::errc() || end != word.data() + word.size() || !(number >= 0)) {
		exitWithUsage();
	}
	return number;
}

std::uint32_t countAfter(const CommandLine& arguments, int& i) {
	const double number = numberAfter(arguments, i);
	if (number < 1 || number != double(std::uint32_t(number))) {
		exitWithUsage();
	}
	return std::uint32_t(number);
}

FrameView viewAfter(const CommandLine& arguments, int& i) {
	const std::string word = wordAfter(arguments, i);
	if (word != "shaded" && word != "steps" && word != "normals") {
		exitWithUsage();
	}
	return word == "steps" ? FrameView::Steps : (word == "normals" ? FrameView::Normals : FrameView::Shaded);
}

bool switchAfter(const CommandLine& arguments, int& i) {
	const std::string word = wordAfter(arguments, i);
	if (word != "on" && word != "off") {
		exitWithUsage();
	}
	return word == "on";
}

bool readSwitch(ViewerOptions& options, const std::string& flag) {
	if (flag == "--headless") {
		options.headless = true;
		return true;
	}
	if (flag == "--validate") {
		options.validate = true;
		return true;
	}
	if (flag == "--wait") {
		options.wait = true;
		return true;
	}
	return false;
}

bool readFrameValue(ViewerOptions& options, const CommandLine& arguments, int& i) {
	const std::string flag = arguments.values[i];
	if (flag == "--out") {
		options.out = wordAfter(arguments, i);
		return true;
	}
	if (flag == "--report") {
		options.report = wordAfter(arguments, i);
		return true;
	}
	if (flag == "--frames") {
		options.frames = int(countAfter(arguments, i));
		return true;
	}
	if (flag == "--seconds") {
		options.seconds = numberAfter(arguments, i);
		return true;
	}
	if (flag == "--size") {
		options.width  = countAfter(arguments, i);
		options.height = countAfter(arguments, i);
		return true;
	}
	return false;
}

bool readPassSwitch(ViewerOptions& options, const CommandLine& arguments, int& i) {
	const std::string flag = arguments.values[i];
	if (flag == "--shadows") {
		options.shadows = switchAfter(arguments, i);
		return true;
	}
	if (flag == "--shadow-half") {
		options.shadowHalf = switchAfter(arguments, i);
		return true;
	}
	if (flag == "--specular") {
		options.specular = switchAfter(arguments, i);
		return true;
	}
	if (flag == "--upscale") {
		options.upscale = switchAfter(arguments, i);
		return true;
	}
	return false;
}

bool readSceneValue(ViewerOptions& options, const CommandLine& arguments, int& i) {
	const std::string flag = arguments.values[i];
	if (flag == "--time") {
		options.time = numberAfter(arguments, i);
		return true;
	}
	if (flag == "--view") {
		options.view = viewAfter(arguments, i);
		return true;
	}
	if (flag == "--near") {
		options.near = numberAfter(arguments, i);
		return true;
	}
	if (flag == "--threads") {
		options.threads = int(countAfter(arguments, i));
		return true;
	}
	if (flag == "--builders") {
		options.builders = int(countAfter(arguments, i));
		return true;
	}
	if (flag == "--reserve") {
		options.reserve = numberAfter(arguments, i);
		return true;
	}
	if (flag == "--memory") {
		options.memory = numberAfter(arguments, i);
		return true;
	}
	return false;
}

void readViewerArgument(ViewerOptions& options, const CommandLine& arguments, int& i) {
	const std::string word = arguments.values[i];
	if (readSwitch(options, word) || readFrameValue(options, arguments, i) || readPassSwitch(options, arguments, i) || readSceneValue(options, arguments, i)) {
		return;
	}
	if (word.starts_with("--") || !options.scene.empty()) {
		exitWithUsage();
	}
	options.scene = word;
}

bool namesFlag(const CommandLine& arguments, const std::string& flag) {
	for (int i = 1; i < arguments.count; ++i) {
		if (arguments.values[i] == flag) {
			return true;
		}
	}
	return false;
}

ViewerOptions viewerOptions(const CommandLine& arguments) {
	ViewerOptions options = defaultViewerOptions();
	for (int i = 1; i < arguments.count; ++i) {
		readViewerArgument(options, arguments, i);
	}
	if (!namesFlag(arguments, "--shadow-half")) {
		options.shadowHalf = options.upscale;
	}
	if (options.headless && options.out.empty()) {
		std::fprintf(stderr, "kodanuki_view: --headless needs --out\n");
		std::exit(1);
	}
	return options;
}

}
