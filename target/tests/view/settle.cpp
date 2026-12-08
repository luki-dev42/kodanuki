#include "view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kodanuki::viewer {

constexpr int settledFrames = 256;
constexpr int settledPairs  = 8;
constexpr int earlyFrames   = 64;

const PixelBox galleryGlass = {
	.left   = 27,
	.top    = 70,
	.width  = 60,
	.height = 63,
};

static Difference stillChange(const std::string& path) {
	ShownScene shown = shownScene(path, {});
	Image last       = drawnFrames(shown, std::nullopt, settledFrames);
	Difference most  = {
		.largest = 0,
		.changed = 0,
	};
	for (int pair = 0; pair < settledPairs; ++pair) {
		const Image next        = drawnFrames(shown, std::nullopt, 1);
		const Difference change = differenceOf(last, next, 2);
		most.largest            = std::max(most.largest, change.largest);
		most.changed            = std::max(most.changed, change.changed);
		last                    = next;
	}
	closeShownScene(shown);
	std::printf("settle %s: largest %d, changed %d\n", path.c_str(), most.largest, most.changed);
	return most;
}

static void checkStillFrames(const std::string& path) {
	const Difference change = stillChange(path);
	expect(change.largest <= 6, path + ": a settled frame changes by at most 6 levels");
	expect(change.changed <= 8, path + ": a settled frame changes at most 8 pixels by more than 2 levels");
}

static void checkReturnedView(const std::string& path) {
	ShownScene shown    = shownScene(path, { "--upscale", "off" });
	const Camera camera = sceneCamera(shown);
	Camera moved        = camera;
	moved.eye.x += 1.5;
	moved.target.z += 0.5;
	const Image first = drawnFrames(shown, camera, 100);
	drawnFrames(shown, moved, 30);
	const Image back = drawnFrames(shown, camera, 100);
	closeShownScene(shown);
	const Difference change = differenceOf(first, back, 0);
	std::printf("return %s: largest %d, changed %d\n", path.c_str(), change.largest, change.changed);
	expect(change.largest <= 1, path + ": a view flown away and back shows the same frame");
}

static double meanLevels(const Image& a, const Image& b, const PixelBox& box) {
	double sum = 0;
	for (int y = box.top; y < box.top + box.height; ++y) {
		for (int x = box.left; x < box.left + box.width; ++x) {
			for (int c = 0; c < 3; ++c) {
				const std::size_t at = 3 * (std::size_t(y) * a.width + x) + c;
				sum += std::abs(a.rgb[at] - b.rgb[at]) * 255;
			}
		}
	}
	return sum / (3.0 * box.width * box.height);
}

static void checkEarlyGlass() {
	ShownScene shown  = shownScene("scenes/gallery.sdf", {});
	const Image early = drawnFrames(shown, std::nullopt, earlyFrames);
	const Image late  = drawnFrames(shown, std::nullopt, settledFrames - earlyFrames);
	closeShownScene(shown);
	const double change = meanLevels(early, late, galleryGlass);
	std::printf("settle early glass: %.2f levels\n", change);
	expect(change <= 1.3, "what a glass shows after 64 frames is within 1.3 levels of it after 256 on average");
}

void checkSettling() {
	checkStillFrames("scenes/gallery.sdf");
	checkStillFrames("scenes/sapphire.sdf");
	checkReturnedView("scenes/gallery.sdf");
	checkEarlyGlass();
}

}
