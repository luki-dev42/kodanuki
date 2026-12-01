#pragma once

#include "sdf/scene.h"

namespace kodanuki::viewer {

/**
 * Where a clip's play stands.
 */
struct Playback {
	/**
	 * The clip's time shown, in seconds.
	 */
	double at;
	/**
	 * Whether the clip waits.
	 */
	bool paused;
};

/**
 * What changed the play since the last frame.
 */
struct PlayInput {
	/**
	 * Whether P was pressed: the play pauses or goes on.
	 */
	bool pause;
	/**
	 * The clip frames stepped by the arrows: -1 back, 1 on, 0 none.
	 */
	int step;
	/**
	 * The wall-clock seconds since the last frame.
	 */
	double seconds;
};

/**
 * Return the play of a clip from its start, or paused at a still's
 * time.
 *
 * @param time The still's time, where `--time` names one.
 * @param still Whether one is named.
 */
Playback startedPlayback(double time, bool still);

/**
 * Return the play after a frame: P pauses or goes on; an arrow steps to
 * the clip frame before or after the one shown (`floor(at * rate)` plus
 * the step); else the time runs on by the wall clock unless paused. The
 * clip loops: a time past its end starts again from its start, one
 * before its start comes from its end. A still (no clip) stays at its
 * time.
 *
 * @param playback The play before.
 * @param input What changed it.
 * @param clip The scene's clip.
 */
Playback playedOn(const Playback& playback, const PlayInput& input, const Clip& clip);

/**
 * Return the time of the clip frame a play shows: frame k is the scene
 * at k / rate; a still's time as it is.
 *
 * @param playback The play.
 * @param clip The scene's clip.
 */
double frameTime(const Playback& playback, const Clip& clip);

}
