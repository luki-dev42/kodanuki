#include "view.h"

#include <cmath>
#include <cstdio>

namespace kodanuki::viewer {

const char* const tintedText = R"(render {
	width     = 320;
	height    = 200;
	tolerance = 2;
}

camera {
	eye    = [0, -6, 1.5];
	target = [0, 5, 1.5];
	fov    = 0.6;
}

grade {
	exposure = 1;
	curve    = clamped;
}

sky gradient {
	zenith  = [0, 0, 0];
	horizon = [0, 0, 0];
	ground  = [0, 0, 0];
}

light sphere {
	at     = [0, 3.5, 4];
	radius = 0.3;
	power  = [12, 12, 12];
}

let wall = matte([0.8, 0.8, 0.8]);
let tint = glass(refraction = 1, absorb = [2, 0.5, 0], roughness = 0);

paint(wall) at([0, 5.5, 1.5]) box([20, 1, 10], 0);
paint(tint) at([-2, 2, 1.5]) box([4, 0.5, 6], 0);
)";

static void checkTintedWall() {
	ShownScene shown      = shownScene(writtenScene("tinted", tintedText), {});
	const Image image     = drawnFrames(shown, std::nullopt, 64);
	const PixelBox behind = {
		.left   = 80,
		.top    = 70,
		.width  = 60,
		.height = 60,
	};
	const PixelBox open = {
		.left   = 180,
		.top    = 70,
		.width  = 60,
		.height = 60,
	};
	const MeanColour seen = linearMean(image, behind);
	const MeanColour bare = linearMean(image, open);
	closeShownScene(shown);
	const double kept[3]   = { seen.red / bare.red, seen.green / bare.green, seen.blue / bare.blue };
	const double absorb[3] = { 2, 0.5, 0 };
	std::printf("glass tinted: kept %.3f %.3f %.3f\n", kept[0], kept[1], kept[2]);
	for (int c = 0; c < 3; ++c) {
		expect(std::abs(kept[c] / std::exp(-absorb[c] * 0.5) - 1) < 0.1, "a wall seen through half a metre of glass keeps exp(-absorb 0.5) of its light");
	}
}

void checkGlass() {
	checkTintedWall();
}

}
