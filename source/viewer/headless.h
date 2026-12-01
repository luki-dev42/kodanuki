#pragma once

#include "viewer/options.h"

namespace kodanuki::viewer {

/**
 * Draw frames without a window, write the last frame's shown bytes
 * (what the window would show) as a PPM, and the report where one is
 * asked for.
 *
 * Without a scene it draws the test pattern. With one, each frame is
 * the scene's first hit at the clip's time (frame k at k / 30 s, the
 * clip looping, or `--time`) through the scene's camera; with `--wait`
 * a frame is drawn again, the builds it asked for waited for, until it
 * asks for nothing (at most 200 times). Its tree's step runs between
 * frames as in the window. It prints the frames' times and the tree's
 * counts. A Vulkan error prints a message and exits 1.
 *
 * @param options The scene, the frame's size, how many frames, the
 * PPM, the report and validation.
 */
void drawHeadless(const ViewerOptions& options);

}
