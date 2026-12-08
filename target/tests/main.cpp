#include "check.h"
#include "core/plugin.h"
#include "core/render.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <utility>

namespace kodanuki {

void checkExecution();
void checkFaces();
void checkFlight();
void checkGeneric();
void checkLanguage();
void checkLeaves();
void checkLight();
void checkNumbers();
void checkRun();
void checkSampler();
void checkSequence();
void checkShading();
void checkSpectral();
void checkStopping();
void checkTransport();
void checkTree();
void checkWalk();
void checkWeight();

static int& failures() {
	static int count = 0;
	return count;
}

static const char* fileOf(const std::source_location& location) {
	const char* slash = std::strrchr(location.file_name(), '/');
	return slash ? slash + 1 : location.file_name();
}

void check(bool passed, const char* what, std::source_location location) {
	if (!passed) {
		std::printf("FAIL %s:%u: %s\n", fileOf(location), unsigned(location.line()), what);
		failures() += 1;
	}
}

void checkNear(const Near& near, std::source_location location) {
	if (!(std::abs(near.got - near.want) <= near.tolerance)) {
		std::printf("FAIL %s:%u: %s: got %.9g, want %.9g\n", fileOf(location), unsigned(location.line()), near.what, near.got, near.want);
		failures() += 1;
	}
}

static Options testOptions(const FrameInput& input) {
	Choices choices   = defaultChoices();
	choices.execution = input.execution;
	choices.threads   = input.threads;
	return Options {
		.sources   = {},
		.sinks     = {},
		.observers = {},
		.choices   = choices,
		.out       = "",
		.pfm       = "",
		.time      = std::nullopt,
		.width     = input.lens.width,
		.height    = input.lens.height,
		.arguments = CommandLine { .count = 0, .values = nullptr },
	};
}

static Renderer testRenderer(const FrameInput& input, const FrameStep& step) {
	const SceneFile file = {
		.scene    = input.geometry.scene,
		.looks    = input.looks,
		.lighting = input.lighting,
		.shot     = input.shot,
		.timed    = false,
	};

	const FrameState frame = {
		.index     = 0,
		.time      = 0,
		.camera    = input.shot.camera,
		.change    = Change::None,
		.restarted = false,
	};

	const Drawn drawn = {
		.image   = blankImage(0, 0),
		.samples = 0,
		.rounds  = 0,
	};

	Renderer renderer = {
		.file         = file,
		.options      = testOptions(input),
		.geometry     = testPlugin("geometry/tree"),
		.transport    = input.transport,
		.execution    = testPlugin(input.execution),
		.sources      = {},
		.sinks        = {},
		.observers    = {},
		.preparations = input.preparations,
		.stopping     = input.stopping,
		.frame        = frame,
		.world        = World { .geometry = input.geometry },
		.step         = step,
		.history      = emptyHistory(),
		.drawn        = drawn,
		.drawing      = idleDrawing(),
		.observing    = input.observing,
		.states       = States { .held = {} },
		.path         = "",
		.leads        = {},
		.beyond       = {},
	};

	keptState(renderer, input.transport.name, std::shared_ptr<void>(std::shared_ptr<void>(), const_cast<void*>(input.transportWorld)));
	return renderer;
}

Framed framedBy(const FrameInput& input, const FrameStep& step, History history) {
	Renderer renderer = testRenderer(input, step);
	renderer.history  = std::move(history);
	drawnFrame(renderer);
	return Framed {
		.image   = std::move(renderer.drawn.image),
		.history = std::move(renderer.history),
		.samples = renderer.drawn.samples,
		.rounds  = renderer.drawn.rounds,
	};
}

Framed stillFrame(const FrameInput& input) {
	const StepQuery first = {
		.lens   = input.lens,
		.change = Change::None,
	};

	return framedBy(input, firstStep(first), emptyHistory());
}

ChosenMembers coreChosen() {
	return ChosenMembers {
		.sampling   = coreSampling(),
		.strategies = coreStrategies(),
	};
}

ChosenMembers defaultChosen() {
	ChosenMembers chosen = {
		.sampling   = defaultSampling(),
		.strategies = coreStrategies(),
	};

	chosen.strategies.members.push_back(StrategyMember::Join);
	return chosen;
}

const Plugin& testPlugin(const std::string& name) {
	static std::map<std::string, Plugin> plugins;
	if (plugins.count(name) == 0) {
		plugins.emplace(name, pluginNamed(name));
	}
	return plugins.at(name);
}

static std::vector<Plugin> testPlugins(const std::vector<std::string>& names) {
	std::vector<Plugin> plugins;
	for (const std::string& name : names) {
		plugins.push_back(testPlugin(name));
	}
	return plugins;
}

std::vector<Plugin> testPreparations(const std::vector<std::string>& names) {
	return orderedPreparations(testPlugins(names));
}

std::vector<std::string> defaultPreparations() {
	return { "sampler/sky_map", "sampler/glowing_surfaces", "sampler/toward_mirrors", "sampler/highlight_guide", "strategy/join" };
}

const char* writeScene(const char* name, const char* text) {
	static std::string path;
	const char* directory = std::getenv("TMPDIR");
	path                  = std::string(directory ? directory : "/tmp") + "/kodanuki_" + name + ".sdf";
	std::ofstream(path) << text;
	return path.c_str();
}

struct CheckStage {
	const char* name;
	void (*run)();
};

static std::vector<CheckStage> everyStage() {
	return {
		{ "language", checkLanguage },
		{ "numbers", checkNumbers },
		{ "tree", checkTree },
		{ "face", checkFaces },
		{ "walk", checkWalk },
		{ "spectral", checkSpectral },
		{ "shading", checkShading },
		{ "light", checkLight },
		{ "weight", checkWeight },
		{ "transport", checkTransport },
		{ "execution", checkExecution },
		{ "sampler", checkSampler },
		{ "stopping", checkStopping },
		{ "sequence", checkSequence },
		{ "run", checkRun },
		{ "generic", checkGeneric },
		{ "flight", checkFlight },
		{ "leaves", checkLeaves },
	};
}

static bool stageNamed(const std::vector<std::string>& names, const std::string& name) {
	return std::find(names.begin(), names.end(), name) != names.end();
}

static std::string unknownStage(const std::vector<std::string>& names) {
	std::vector<std::string> known;
	for (const CheckStage& stage : everyStage()) {
		known.push_back(stage.name);
	}
	for (const std::string& name : names) {
		if (!stageNamed(known, name)) {
			return name;
		}
	}
	return "";
}

static void runStages(const std::vector<std::string>& names) {
	for (const CheckStage& stage : everyStage()) {
		if (names.empty() || stageNamed(names, stage.name)) {
			stage.run();
		}
	}
}

}

int main(int count, char** values) {
	std::setvbuf(stdout, nullptr, _IOLBF, 0);
	const std::vector<std::string> names(values + 1, values + count);
	const std::string unknown = kodanuki::unknownStage(names);
	if (!unknown.empty()) {
		std::printf("FAIL no stage is named %s\n", unknown.c_str());
		return 1;
	}
	kodanuki::runStages(names);
	if (kodanuki::failures() == 0) {
		std::printf("all checks passed\n");
	}
	return kodanuki::failures() == 0 ? 0 : 1;
}
