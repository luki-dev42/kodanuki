#pragma once

#include "core/plugin.h"
#include "shared/image.h"

#include <string>

namespace kodanuki {

/**
 * Return an image graded as text a terminal shows in colour.
 *
 * A cell holds two pixels, one above the other: the upper half block
 * (U+2580) in the upper pixel's colour on the lower pixel's, each set
 * by its 24-bit escape sequence. A line of cells ends by resetting the
 * colours and a new line; the lower pixels of an odd height's last
 * line are black.
 *
 * @param image The image.
 * @param grade The grade.
 */
std::string terminalText(const Image& image, const Grade& grade);

/**
 * Return the plugin `sink/terminal` as the core lists it: each frame
 * printed to stdout as terminalText(), a frame after the first over
 * the one before it.
 */
Plugin sinkTerminalPlugin();

} // namespace kodanuki
