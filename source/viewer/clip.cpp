#include "viewer/clip.h"

#include <cmath>

namespace kodanuki::viewer {

Playback startedPlayback(double time, bool still) {
	return Playback {
		.at     = time,
		.paused = still,
	};
}

static bool playsClip(const Clip& clip) {
	return clip.duration > 0 && clip.rate > 0;
}

static double looped(double at, double duration) {
	return at - duration * std::floor(at / duration);
}

static double frameIndex(double at, const Clip& clip) {
	return std::floor(at * clip.rate + 1e-6);
}

Playback playedOn(const Playback& playback, const PlayInput& input, const Clip& clip) {
	const bool paused = playback.paused != input.pause;
	if (!playsClip(clip)) {
		return Playback {
			.at     = playback.at,
			.paused = paused,
		};
	}
	const double stepped = (frameIndex(playback.at, clip) + input.step) / clip.rate;
	const double ran     = playback.at + (paused ? 0 : input.seconds);
	return Playback {
		.at     = looped(input.step != 0 ? stepped : ran, clip.duration),
		.paused = paused,
	};
}

double frameTime(const Playback& playback, const Clip& clip) {
	if (!playsClip(clip)) {
		return playback.at;
	}
	return frameIndex(playback.at, clip) / clip.rate;
}

}
