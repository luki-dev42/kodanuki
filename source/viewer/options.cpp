#include "viewer/options.h"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <system_error>

namespace kodanuki::viewer {

const char* const viewerUsage = "usage: kodanuki_view [scene.sdf] [--size w h] [--seconds s] [--validate] [--headless --out image.ppm [--frames n] [--report report.json]]\n";

void exitWithUsage() {
	std::fputs(viewerUsage, stderr);
	std::exit(1);
}

ViewerOptions defaultViewerOptions() {
	return ViewerOptions {
		.scene    = "",
		.headless = false,
		.out      = "",
		.report   = "",
		.width    = 960,
		.height   = 600,
		.frames   = 1,
		.seconds  = 0,
		.validate = false,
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

bool readSwitch(ViewerOptions& options, const std::string& flag) {
	if (flag == "--headless") {
		options.headless = true;
		return true;
	}
	if (flag == "--validate") {
		options.validate = true;
		return true;
	}
	return false;
}

bool readValue(ViewerOptions& options, const CommandLine& arguments, int& i) {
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

void readViewerArgument(ViewerOptions& options, const CommandLine& arguments, int& i) {
	const std::string word = arguments.values[i];
	if (readSwitch(options, word) || readValue(options, arguments, i)) {
		return;
	}
	if (word.starts_with("--") || !options.scene.empty()) {
		exitWithUsage();
	}
	options.scene = word;
}

ViewerOptions viewerOptions(const CommandLine& arguments) {
	ViewerOptions options = defaultViewerOptions();
	for (int i = 1; i < arguments.count; ++i) {
		readViewerArgument(options, arguments, i);
	}
	if (options.headless && options.out.empty()) {
		std::fprintf(stderr, "kodanuki_view: --headless needs --out\n");
		std::exit(1);
	}
	return options;
}

}
