#include "core/options.h"
#include "core/render.h"
#include "shared/command_line.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <sys/ioctl.h>
#include <unistd.h>
#include <utility>
#include <vector>

using namespace kodanuki;

static winsize terminalCells() {
	winsize cells;
	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &cells) != 0 || cells.ws_col == 0 || cells.ws_row < 2) {
		cells.ws_col = 80;
		cells.ws_row = 24;
	}
	return cells;
}

static double fittedScale(const Options& asked, const winsize& cells) {
	return std::min(double(cells.ws_col) / asked.width, 2.0 * (cells.ws_row - 1) / asked.height);
}

static std::vector<std::string> terminalWords(const CommandLine& arguments, const Options& asked, double scale) {
	const int width  = std::max(2, int(asked.width * scale));
	const int height = std::max(2, int(asked.height * scale) / 2 * 2);
	std::vector<std::string> words(arguments.values, arguments.values + arguments.count);
	words.insert(words.end(), { "--size", std::to_string(width), std::to_string(height), "--use", "sink=terminal" });
	return words;
}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: kodanuki_terminal scene.sdf [the flags of kodanuki but --size, --out and --pfm]\n");
		return 1;
	}

	const CommandLine arguments = {
		.count  = argc,
		.values = argv,
	};

	SceneFile file                 = sceneAtOrExit(argv[1], timeArgument(arguments));
	const Options asked            = readOptions(file, arguments);
	std::vector<std::string> words = terminalWords(arguments, asked, fittedScale(asked, terminalCells()));
	std::vector<char*> values      = wordValues(words);

	const CommandLine fitted = {
		.count  = int(values.size()),
		.values = values.data(),
	};

	const Options options = readOptions(file, fitted);
	return render(std::move(file), options);
}
