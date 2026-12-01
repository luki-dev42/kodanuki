#pragma once

#include "viewer/fly.h"
#include "viewer/options.h"

#include <SDL3/SDL.h>

namespace kodanuki::viewer {

/**
 * What the person did in the window since the last frame.
 */
struct WindowInput {
	/**
	 * Escape was pressed or the window closed.
	 */
	bool closed;
	/**
	 * The window's pixel size changed.
	 */
	bool resized;
	/**
	 * R was pressed (not a key repeat): the scene file is loaded again.
	 */
	bool reload;
	/**
	 * P was pressed an odd number of times: the clip pauses or goes on.
	 */
	bool pause;
	/**
	 * The clip frames stepped by the arrows: right on, left back.
	 */
	int step;
	/**
	 * C was pressed (not a key repeat): the flight ends and the scene's
	 * camera shows again.
	 */
	bool landed;
	/**
	 * The view the number keys chose (1 steps, 2 normals), or none; the
	 * window shows it, or the shaded view where it shows it already.
	 */
	std::optional<FrameView> view;
	/**
	 * The keys held, the mouse turned with its right button held, the
	 * wheel turned (flipped wheels honoured).
	 */
	Steering steering;
};

/**
 * Return what the person did since the last poll: the window's events
 * taken, then the keys held read. The right mouse button held puts the
 * mouse in relative mode, so it turns the view without leaving the
 * window.
 *
 * @param window The window.
 */
WindowInput polledInput(SDL_Window* window);

}
