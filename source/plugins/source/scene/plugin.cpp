#include "plugins/source/scene/plugin.h"

#include "core/render.h"

#include <algorithm>

namespace kodanuki {

static bool cutBetween(const Clip& clip, double from, double to) {
	return std::any_of(clip.cuts.begin(), clip.cuts.end(), [&](double cut) {
		return cut > from && cut <= to;
	});
}

static void sceneShown(Renderer& renderer, double time, bool cut) {
	if (cut) {
		renderer.frame.change = joinedChange(renderer.frame.change, Change::Cut);
	}
	sceneAt(renderer, time);
	renderer.frame.camera = renderer.file.shot.camera;
}

static bool stillNext(Renderer& renderer) {
	sceneShown(renderer, renderer.options.time.value_or(0), false);
	return renderer.frame.index == 0;
}

static bool clipNext(Renderer& renderer) {
	const Clip& clip = renderer.file.shot.clip;
	const int index  = renderer.frame.index;
	if (index >= clipFrames(clip)) {
		return false;
	}
	const bool cut = index > 0 && cutBetween(clip, (index - 1) / clip.rate, index / clip.rate);
	sceneShown(renderer, index / clip.rate, cut);
	return true;
}

static bool sceneNext(Renderer& renderer) {
	if (renderer.options.time || !(renderer.file.shot.clip.duration > 0)) {
		return stillNext(renderer);
	}
	return clipNext(renderer);
}

Plugin sourceScenePlugin() {
	Hooks hooks     = noHooks();
	hooks.nextFrame = sceneNext;
	return Plugin {
		.name   = "source/scene",
		.point  = Point::Source,
		.effect = Effect::Exact,
		.hooks  = hooks,
		.reads  = Reads::Nothing,
		.after  = {},
	};
}

} // namespace kodanuki
