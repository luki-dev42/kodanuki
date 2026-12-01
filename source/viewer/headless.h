#pragma once

#include "viewer/options.h"

namespace kodanuki::viewer {

/**
 * Draw the test pattern's frames without a window, write the last
 * frame's shown bytes (what the window would show) as a PPM, and the
 * report where one is asked for.
 *
 * Each frame is recorded, submitted and waited for on its own, and its
 * shown image read back. A Vulkan error prints a message and exits 1.
 *
 * @param options The frame's size, how many frames, the PPM, the
 * report and validation.
 */
void drawHeadless(const ViewerOptions& options);

}
