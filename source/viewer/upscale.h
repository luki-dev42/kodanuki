#pragma once

#include "shader/frame_layout.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace kodanuki::viewer {

/**
 * What the upscale pass keeps between frames on the CPU: last frame's
 * camera and whether the camera is settling.
 *
 * With upscaling the frame is drawn at half the shown size each way by
 * a camera jittered a subpixel a frame, through the four shown pixels'
 * centres within a drawn pixel in turn, so each shown pixel is sampled
 * every fourth frame. The upscale pass (`upscale.comp`) blends this
 * frame's samples into last frame's upscaled frame where that saw the
 * same point, and writes this frame's upscaled frame and the shown
 * image; two history images take the two roles in turn.
 */
struct UpscaleHistory {
	/**
	 * Last frame's camera, jittered, as the passes read it.
	 */
	CameraBlock last;
	/**
	 * Whether `last` and the history image hold a frame: false at the
	 * start and after a reset.
	 */
	bool held;
	/**
	 * Whether last frame's camera moved from the one before.
	 */
	bool moved;
	/**
	 * How many frames more settle (`settleFlag`): set when the camera
	 * stops, cleared when it moves.
	 */
	std::uint32_t settling;
	/**
	 * How many frames the camera stood still since it settled (or the
	 * history was made, a load landed, or a frame met a node not built
	 * yet), at most `stillFrames`.
	 */
	std::uint32_t still;
	/**
	 * How many frames were upscaled since the history was made: the next
	 * frame's place in the jitter's cycle.
	 */
	std::uint32_t phase;
};

/**
 * A frame's camera for the upscale pass and the history after it.
 */
struct UpscaledFrame {
	/**
	 * The camera block: jittered, with last frame's camera, the shown
	 * size and the upscale pass's flags.
	 */
	CameraBlock camera;
	/**
	 * The history the next frame reads.
	 */
	UpscaleHistory history;
};

/**
 * Return a history that holds no frame: the next upscaled frame reads
 * no last frame.
 */
UpscaleHistory freshHistory();

/**
 * Return the size a frame is drawn at for its shown size: half each
 * way, rounded up, with upscaling, else the shown size.
 *
 * @param shown The shown frame's size in pixels.
 * @param upscale Whether the frame is upscaled.
 */
VkExtent2D drawnSize(VkExtent2D shown, bool upscale);

/**
 * Return a frame's camera for the upscale pass: jittered by the
 * history's phase, last frame's camera, the shown size,
 * `historyResetFlag` where the history holds no frame of the same
 * drawn size, and `settleFlag` in the frames after the camera stopped;
 * and the history after it.
 *
 * @param camera The frame's camera, not jittered.
 * @param history The history before the frame.
 * @param shown The shown frame's size in pixels.
 */
UpscaledFrame upscaledFrame(const CameraBlock& camera, const UpscaleHistory& history, VkExtent2D shown);

}
