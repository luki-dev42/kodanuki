#include "view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kodanuki::viewer {

const char* const roomText = R"(render {
	width     = 320;
	height    = 200;
	tolerance = 2;
}

camera {
	eye    = [0, -7, 3];
	target = [0, 0, 0.8];
	fov    = 0.7;
}

grade {
	exposure = 1;
	curve    = filmic;
}

sky gradient {
	zenith  = [0.05, 0.06, 0.08];
	horizon = [0.08, 0.09, 0.1];
	ground  = [0.02, 0.02, 0.02];
}

light sphere {
	at     = [-3, -3, 5];
	radius = 0.4;
	power  = [120, 120, 120];
}

let ground = matte([0.6, 0.6, 0.6]);
let stone  = matte([0.7, 0.5, 0.4]);
let red    = plastic([0.7, 0.1, 0.1], roughness = 0.2);
let ball   = glass(refraction = 1.5, absorb = [0, 0, 0], roughness = 0);
let mirror = metal([0.95, 0.95, 0.95], roughness = 0);

paint(ground) plane([0, 0, 1], 0);
paint(stone) at([1.8, 0.5, 0.6]) cut {
	box([1.6, 1.6, 1.2], 0);
	box([1.2, 1.2, 0.8], 0);
}
paint(red) at([-0.6, 1.2, 0.5]) sphere(0.5);
paint(ball) at([-1.8, -0.2, 0.7]) sphere(0.7);
paint(stone) at([0.2, -0.6, 0.3]) box([0.6, 0.6, 0.6], 0);
paint(mirror) at([0, 3, 1.5]) box([5, 0.1, 3], 0);
)";

const char* const hiddenLampText = R"(
light sphere {
	at     = [1.8, 0.5, 0.6];
	radius = 0.2;
	power  = [200, 200, 200];
}
)";

const char* const mirroredLampText = R"(
light sphere {
	at     = [0.6, 2.9, 0.25];
	radius = 0.03;
	power  = [8, 8, 8];
}
)";

const PixelBox mirroredBox = {
	.left   = 182,
	.top    = 52,
	.width  = 38,
	.height = 36,
};

static double worstBlock(const Image& a, const Image& b) {
	double worst = 0;
	for (int y = 0; y < a.height; y += 20) {
		for (int x = 0; x < a.width; x += 20) {
			const PixelBox box = {
				.left   = x,
				.top    = y,
				.width  = 20,
				.height = 20,
			};
			const MeanColour p = linearMean(a, box);
			const MeanColour q = linearMean(b, box);
			const double sumA  = p.red + p.green + p.blue;
			const double sumB  = q.red + q.green + q.blue;
			worst              = std::max(worst, std::abs(sumA - sumB) / std::max(sumB, 0.03));
		}
	}
	return worst;
}

static Image settledRoom(const std::string& name, const std::string& text) {
	ShownScene shown  = shownScene(writtenScene(name, text), {});
	const Image image = drawnFrames(shown, std::nullopt, 200);
	closeShownScene(shown);
	return image;
}

static void checkHiddenLamp() {
	const Image open        = settledRoom("room", roomText);
	const Image closed      = settledRoom("room_hidden", std::string(roomText) + hiddenLampText);
	const Difference change = differenceOf(open, closed, 2);
	const double block      = worstBlock(closed, open);
	std::printf("lamps hidden: largest %d, changed %d, worst block %.3f\n", change.largest, change.changed, block);
	expect(change.largest <= 24, "a lamp shut in a closed box changes no pixel by more than 24 levels");
	expect(block <= 0.04, "a lamp shut in a closed box changes no 20 by 20 block by more than 4%");
}

static double meanSum(const Image& image, const PixelBox& box) {
	const MeanColour mean = linearMean(image, box);
	return mean.red + mean.green + mean.blue;
}

static void checkMirroredLamp() {
	const double dark = meanSum(settledRoom("room", roomText), mirroredBox);
	const double lit  = meanSum(settledRoom("room_mirrored", std::string(roomText) + mirroredLampText), mirroredBox);
	std::printf("lamps mirrored: box %.3f, without the lamp %.3f\n", lit, dark);
	expect(lit >= 1.5 * dark, "a lamp just in front of a mirror lights the back of the box the mirror shows");
}

void checkLamps() {
	checkHiddenLamp();
	checkMirroredLamp();
}

}
