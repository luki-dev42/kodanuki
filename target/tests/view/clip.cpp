#include "view.h"

#include <algorithm>
#include <cstdio>

namespace kodanuki::viewer {

constexpr int clipFrames  = 48;
constexpr int clipRate    = 24;
constexpr int shownFrames = 3;

const char* const clipText = R"(render {
	width     = 320;
	height    = 200;
	tolerance = 0.25;
}

clip {
	duration = 2;
	rate     = 24;
}

camera {
	eye    = [0, -30, 3];
	target = [0, 0, 3];
	fov    = 0.5;
}

sky gradient {
	zenith  = [0.02, 0.02, 0.02];
	horizon = [0.02, 0.02, 0.02];
	ground  = [0.02, 0.02, 0.02];
}

paint(matte([0.5, 0.5, 0.5])) plane([0, 0, 1], 0);
paint(matte(#000000, glow = #FF0000, strength = 4)) at([0, 0, 1.5 + 4 * abs(sin(2 * pi * time))]) sphere(1);
)";

static int redPixels(const Image& image) {
	int count = 0;
	for (std::size_t i = 0; i < image.rgb.size(); i += 3) {
		count += image.rgb[i] > 0.5f && image.rgb[i + 1] < 0.2f ? 1 : 0;
	}
	return count;
}

void checkClip() {
	ShownScene shown = shownScene(writtenScene("clip", clipText), { "--upscale", "off", "--shadows", "off" });
	const int whole  = redPixels(drawnFrames(shown, std::nullopt, 4));
	int least        = whole;
	int most         = whole;
	for (int frame = 1; frame <= clipFrames * shownFrames; ++frame) {
		const int red = redPixels(playedFrame(shown, double(frame / shownFrames) / clipRate));
		least         = std::min(least, red);
		most          = std::max(most, red);
	}
	closeShownScene(shown);
	std::printf("clip: the ball covers %d pixels, while it plays %d to %d\n", whole, least, most);
	expect(whole > 300 && 10 * least >= 9 * whole && 10 * most <= 11 * whole, "a clip's moving ball shows whole in every frame: within a tenth of the pixels it covers at rest");
}

}
