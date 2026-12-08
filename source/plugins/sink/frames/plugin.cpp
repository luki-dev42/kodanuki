#include "plugins/sink/frames/plugin.h"

#include "core/render.h"
#include "core/step.h"
#include "shared/image.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <unistd.h>

namespace kodanuki {

static std::string framePath(const std::string& directory, int frame, const char* extension) {
	char name[32];
	std::snprintf(name, sizeof(name), "frame-%04d.%s", frame, extension);
	return (std::filesystem::path(directory) / name).string();
}

static StepSeconds& framesSeconds(void* state) {
	return *static_cast<StepSeconds*>(state);
}

static void framesOpened(Renderer& renderer) {
	if (renderer.options.out.empty()) {
		std::fprintf(stderr, "sink/frames: --out names the directory\n");
		std::exit(1);
	}
	std::filesystem::create_directories(renderer.options.out);
	keptState(renderer, "sink/frames", std::make_shared<StepSeconds>(noSeconds()));
}

static void framesObserved(void* state, const StepEvent& event) {
	addedStep(framesSeconds(state), event);
}

static void framesDelivered(Renderer& renderer, const Image& shown) {
	const int frame        = renderer.frame.index;
	const std::string& out = renderer.options.out;
	StepSeconds& took      = framesSeconds(stateOf(renderer, "sink/frames"));
	writePpm(shown, renderer.file.shot.grade, framePath(out, frame, "ppm"));
	writePfm(shown, framePath(out, frame, "pfm"));
	std::fprintf(stderr, "%sframe %d, %.3f s: prepare %.3f, trace %.3f, keep %.3f; time %g, %.1f samples a pixel, evaluate %.3f s, build %.3f s\n", isatty(STDERR_FILENO) ? "\r\x1b[K" : "", frame, secondsOf(took, LoopStep::DrawFrame), secondsOf(took, LoopStep::Preparations), secondsOf(took, LoopStep::Pass), secondsOf(took, LoopStep::Keeping), renderer.frame.time, renderer.drawn.samples, secondsOf(took, LoopStep::Evaluate), secondsOf(took, LoopStep::BuildWorld));
	took = noSeconds();
}

Plugin sinkFramesPlugin() {
	Hooks hooks        = noHooks();
	hooks.openRenderer = framesOpened;
	hooks.deliverFrame = framesDelivered;
	hooks.observed     = framesObserved;
	return Plugin {
		.name   = "sink/frames",
		.point  = Point::Sink,
		.effect = Effect::Exact,
		.hooks  = hooks,
		.reads  = Reads::Nothing,
		.after  = {},
	};
}

} // namespace kodanuki
