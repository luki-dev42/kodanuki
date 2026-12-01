#pragma once

#include "viewer/options.h"

namespace kodanuki::viewer {

/**
 * Show the test pattern in an SDL window until Escape, the window's
 * close or the end of `--seconds`, then print how many frames it
 * showed.
 *
 * The window draws at most 30 frames a second, which leaves the GPU to
 * the desktop it may share; a resized window gets a new swapchain, and
 * a minimised one draws nothing. An SDL or Vulkan error prints a
 * message and exits 1.
 *
 * @param options The frame's size, the time limit and validation.
 */
void viewInWindow(const ViewerOptions& options);

}
