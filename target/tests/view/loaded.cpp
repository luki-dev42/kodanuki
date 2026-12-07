#include "view.h"
#include "viewer/upload.h"

#include <cstdint>
#include <cstdio>

namespace kodanuki::viewer {

constexpr int mostLoadingFrames = 600;
constexpr int loadedFrames      = 64;

const char* const rangeText = R"(render {
	width     = 320;
	height    = 200;
	tolerance = 0.25;
}

camera {
	eye    = [0, -600, 60];
	target = [0, 0, 60];
	fov    = 0.6;
}

sky physical {
	haze = 1;
}

light sun {
	direction = [-0.5, -0.3, 0.6];
	angle     = 0.0093;
	power     = [3, 3, 3];
}

let rock  = matte([0.6, 0.6, 0.6]);
let grass = matte([0.2, 0.3, 0.1]);

paint(grass) at([0, 0, -5]) box([4000, 4000, 10], 0);
paint(rock) merge(20) {
	at([0, 0, 75]) cone(200, 260, 0);
	at([-260, 120, 50]) cone(150, 200, 0);
	at([240, 160, 60]) cone(170, 220, 0);
	at([60, -40, 90]) turn(z, 0.7) turn(y, 0.6) turn(x, 0.785) box([300, 50, 50], 0);
	at([-120, 30, 70]) turn(z, 2.6) turn(y, 0.5) turn(x, 0.785) box([260, 40, 40], 0);
}
)";

void checkLoaded() {
	const std::string path = writtenScene("range", rangeText);
	ShownScene grown       = shownScene(path, { "--builders", "1" });
	int frames             = 0;
	for (std::uint32_t standIns = 1; frames < mostLoadingFrames && standIns > 0; ++frames) {
		loadingFrame(grown);
		standIns = readAsks(grown.view->buffers, grown.view->options.near).standIns;
	}
	const Image loaded = drawnFrames(grown, std::nullopt, loadedFrames);
	closeShownScene(grown);
	ShownScene settled = shownScene(path, {});
	const Image fresh  = drawnFrames(settled, std::nullopt, loadedFrames);
	closeShownScene(settled);
	const Difference change = differenceOf(loaded, fresh, 20);
	std::printf("loaded range: %d frames grown, changed %d\n", frames, change.changed);
	expect(change.changed <= 20, "a view grown while it is drawn shades as one built at once: at most 20 pixels differ by more than 20 levels");
}

}
