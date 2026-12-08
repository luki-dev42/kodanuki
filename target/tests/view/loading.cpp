#include "view.h"

#include <algorithm>
#include <cstdio>

namespace kodanuki::viewer {

constexpr int loadingFrames = 30;

static int whitePixels(const Image& image) {
	int count = 0;
	for (std::size_t i = 0; i < image.rgb.size(); i += 3) {
		count += std::min({ image.rgb[i], image.rgb[i + 1], image.rgb[i + 2] }) >= 250.0f / 255 ? 1 : 0;
	}
	return count;
}

static void checkLoadingFrames(const std::string& path) {
	ShownScene shown = shownScene(path, {});
	int most         = 0;
	for (int frame = 0; frame < loadingFrames; ++frame) {
		most = std::max(most, whitePixels(loadingFrame(shown)));
	}
	const int settled = whitePixels(drawnFrames(shown, std::nullopt, 200));
	closeShownScene(shown);
	std::printf("loading %s: white %d, settled %d\n", path.c_str(), most, settled);
	expect(most <= 2 * settled + 50, path + ": a frame while the tree grows shows few more white pixels than the settled view");
}

void checkLoading() {
	checkLoadingFrames("scenes/sapphire.sdf");
	checkLoadingFrames("scenes/gallery.sdf");
}

}
