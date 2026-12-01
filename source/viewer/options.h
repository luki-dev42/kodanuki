#pragma once

#include "core/options.h"

#include <cstdint>
#include <string>

namespace kodanuki::viewer {

/**
 * What the viewer's command line asks for.
 */
struct ViewerOptions {
	/**
	 * The scene file, or empty for the test pattern.
	 */
	std::string scene;
	/**
	 * Whether the frames are drawn without a window (`--headless`).
	 */
	bool headless;
	/**
	 * The PPM the last frame's shown bytes go to (`--out`), or empty.
	 */
	std::string out;
	/**
	 * The JSON report of a headless run (`--report`), or empty.
	 */
	std::string report;
	/**
	 * The frame's width in pixels (`--size w h`).
	 */
	std::uint32_t width;
	/**
	 * The frame's height in pixels.
	 */
	std::uint32_t height;
	/**
	 * How many frames a headless run draws (`--frames`).
	 */
	int frames;
	/**
	 * How many seconds the window stays open (`--seconds`); 0 keeps it
	 * open until Escape or close.
	 */
	double seconds;
	/**
	 * Whether the Khronos validation layer runs and prints its messages
	 * (`--validate`).
	 */
	bool validate;
};

/**
 * Return the viewer's options read from its command line.
 *
 * An unknown or incomplete flag prints the usage and exits 1, and so
 * does `--headless` without `--out`. The frame is 960 by 600 pixels
 * unless `--size` says otherwise.
 *
 * @param arguments The command line.
 */
ViewerOptions viewerOptions(const CommandLine& arguments);

}
