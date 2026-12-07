#pragma once

#include "shader/frame_layout.h"
#include "shared/command_line.h"

#include <cstdint>
#include <optional>
#include <string>

namespace kodanuki::viewer {

/**
 * What a scene frame shows of each pixel's camera ray.
 */
enum class FrameView : std::uint32_t {
	/**
	 * The shaded picture: each hit's colour (its material's, or its
	 * pattern's through its ramp) lit by the sun where the sun sees it
	 * and by the sky, a glass by its mirror and refraction, a miss the
	 * sky, far hits fading into the horizon.
	 */
	Shaded = shadedView,
	/**
	 * The cells the ray walked: none black, 64 green, 256 red, 1024 and
	 * more white.
	 */
	Steps = stepsView,
	/**
	 * The hit's normal as a colour (0.5 + 0.5 n), far hits fading into
	 * the horizon, a miss the sky.
	 */
	Normals = normalsView,
};

/**
 * What the viewer's command line asks for.
 */
struct ViewerOptions {
	/**
	 * The scene file, or empty for the test pattern.
	 */
	std::string scene;
	/**
	 * Whether the frames are drawn without a window (`--headless`).
	 */
	bool headless;
	/**
	 * The PPM the last frame's shown bytes go to (`--out`), or empty.
	 */
	std::string out;
	/**
	 * The JSON report of a headless run (`--report`), or empty.
	 */
	std::string report;
	/**
	 * The frame's width in pixels (`--size w h`); 0 for the scene's
	 * render width (960 for the test pattern).
	 */
	std::uint32_t width;
	/**
	 * The frame's height in pixels; 0 for the scene's render height (600
	 * for the test pattern).
	 */
	std::uint32_t height;
	/**
	 * How many frames a headless run draws (`--frames`).
	 */
	int frames;
	/**
	 * How many seconds the window stays open (`--seconds`); 0 keeps it
	 * open until Escape or close.
	 */
	double seconds;
	/**
	 * Whether the Khronos validation layer runs and prints its messages
	 * (`--validate`).
	 */
	bool validate;
	/**
	 * Whether a headless run draws each frame again, the builds it asked
	 * for waited for, until it asks for nothing (`--wait`): a settled
	 * frame. Such a run keeps no stale nodes.
	 */
	bool wait;
	/**
	 * Whether a headless run starts frame k at k / 30 s of the wall clock
	 * and takes each maintenance when it is done, as the window does
	 * (`--paced`), rather than drawing the frames back to back.
	 */
	bool paced;
	/**
	 * The time a still of the scene is shown at (`--time`); none where
	 * the scene's clip plays.
	 */
	std::optional<double> time;
	/**
	 * What the frame shows (`--view shaded|steps|normals`).
	 */
	FrameView view;
	/**
	 * Whether the shadow pass traces the sun's visibility at each camera
	 * hit (`--shadows on|off`); without it every hit is lit.
	 */
	bool shadows;
	/**
	 * Whether the specular pass traces the mirror and the refraction of
	 * each smooth glass the camera's rays hit (`--specular on|off`);
	 * without it a glass shows the sky by Fresnel.
	 */
	bool specular;
	/**
	 * How many rays of each kind (sun, sky, lamp) the shadow pass traces
	 * from each drawn pixel a frame (`--shadow-rays`): more settle the
	 * shadows sooner at their cost.
	 */
	std::uint32_t shadowRays;
	/**
	 * Whether the frame is drawn at half the shown size each way and
	 * upscaled to it by the upscale pass (`--upscale on|off`).
	 */
	bool upscale;
	/**
	 * How near, in metres, an asked node is built ahead of every older
	 * ask (`--near`).
	 */
	double near;
	/**
	 * How many threads the tree's own work runs on: its object boxes and
	 * the tiles it runs between frames (`--threads`).
	 */
	int threads;
	/**
	 * How many threads build the nodes the GPU asks for (`--builders`).
	 */
	int builders;
	/**
	 * How many megabytes the tree reserves for its arrays (`--reserve`),
	 * which the GPU maps where they lie.
	 */
	double reserve;
	/**
	 * How many megabytes the tree holds before it forgets the cells no
	 * ray entered lately (`--memory`), 0 for a quarter of the machine's
	 * memory.
	 */
	double memory;
};

/**
 * Return the viewer's options read from its command line.
 *
 * An unknown or incomplete flag prints the usage and exits 1, and so
 * does `--headless` without `--out`. The tree's work runs on 3 threads
 * and its builders on the rest of the machine's (at least one) unless
 * `--threads` and `--builders` say otherwise; the tree reserves 768
 * megabytes unless `--reserve` says otherwise. The frame is shaded,
 * with shadows (one ray of each kind a drawn pixel) and the specular
 * pass, upscaled, and asks
 * met within 1000 metres go first, unless the flags say otherwise.
 *
 * @param arguments The command line.
 */
ViewerOptions viewerOptions(const CommandLine& arguments);

}
