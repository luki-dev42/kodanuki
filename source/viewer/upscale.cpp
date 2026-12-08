#include "viewer/upscale.h"

#include <array>

namespace kodanuki::viewer {

constexpr std::uint32_t settleFrames = 4;

constexpr std::uint32_t stillFrames = 1024;

constexpr std::array<std::array<float, 2>, jitterPhases> shownCentres = { {
	{ -0.25f, -0.25f },
	{ 0.25f, 0.25f },
	{ 0.25f, -0.25f },
	{ -0.25f, 0.25f },
} };

UpscaleHistory freshHistory() {
	return UpscaleHistory {
		.last     = {},
		.held     = false,
		.moved    = false,
		.settling = 0,
		.still    = 0,
		.phase    = 0,
	};
}

VkExtent2D drawnSize(VkExtent2D shown, bool upscale) {
	if (!upscale) {
		return shown;
	}
	return { (shown.width + 1) / 2, (shown.height + 1) / 2 };
}

static CameraBlock jittered(const CameraBlock& camera, std::array<float, 2> by) {
	CameraBlock moved  = camera;
	const float across = 2.0f * by[0] / float(camera.width);
	const float down   = 2.0f * by[1] / float(camera.height);
	for (std::size_t axis = 0; axis < 3; ++axis) {
		moved.forward[axis] += across * camera.right[axis] - down * camera.up[axis];
	}
	moved.right[3] = by[0];
	moved.up[3]    = by[1];
	return moved;
}

static bool sameSize(const CameraBlock& a, const CameraBlock& b) {
	return a.width == b.width && a.height == b.height;
}

static bool sameView(const CameraBlock& a, const CameraBlock& b) {
	for (std::size_t i = 0; i < 3; ++i) {
		if (a.eye[i] != b.eye[i] || a.right[i] != b.right[i] || a.up[i] != b.up[i]) {
			return false;
		}
	}
	return true;
}

static std::uint32_t settlingAfter(const UpscaleHistory& history, bool moved) {
	if (moved) {
		return 0;
	}
	return history.moved ? settleFrames : history.settling;
}

static CameraBlock withLast(const CameraBlock& camera, const UpscaleHistory& history, VkExtent2D shown) {
	CameraBlock linked = camera;
	linked.lastEye     = history.last.eye;
	linked.lastForward = history.last.forward;
	linked.lastRight   = history.last.right;
	linked.lastUp      = history.last.up;
	linked.lastWidth   = history.last.width;
	linked.lastHeight  = history.last.height;
	linked.shownWidth  = shown.width;
	linked.shownHeight = shown.height;
	return linked;
}

UpscaledFrame upscaledFrame(const CameraBlock& camera, const UpscaleHistory& history, VkExtent2D shown) {
	const CameraBlock now        = jittered(camera, shownCentres[history.phase % jitterPhases]);
	const bool reset             = !history.held || !sameSize(now, history.last);
	const bool moved             = history.held && !sameView(now, history.last);
	const std::uint32_t settling = settlingAfter(history, moved);
	CameraBlock pushed           = withLast(now, history, shown);
	pushed.flags |= (reset ? historyResetFlag : 0) | (settling > 0 ? settleFlag : 0);
	return UpscaledFrame {
		.camera  = pushed,
		.history = UpscaleHistory {
			.last     = now,
			.held     = true,
			.moved    = moved,
			.settling = settling > 0 ? settling - 1 : 0,
			.still    = reset || moved || settling > 0 ? 0 : std::min(history.still + 1, stillFrames),
			.phase    = history.phase + 1,
		},
	};
}

}
