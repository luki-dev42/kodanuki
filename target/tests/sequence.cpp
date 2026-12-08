#include "check.h"
#include "core/frame.h"
#include "core/history.h"
#include "core/pixels.h"
#include "core/plugin.h"
#include "plugins/strategy/join/pass.h"
#include "plugins/transport/paths/camera.h"
#include "plugins/transport/paths/feature.h"
#include "plugins/transport/paths/paths.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace kodanuki {

struct SequenceScene {
	const SceneFile& file;
	const Geometry& geometry;
	const PathsWorld& paths;
};

static bool sameBytes(const void* a, const void* b, std::size_t size) {
	return std::memcmp(a, b, size) == 0;
}

constexpr int stillFrames = 6;

struct SequenceSetup {
	Shot shot;
	Lens lens;
	std::vector<Plugin> preparations;
};

static SequenceSetup sequenceSetup(const SceneFile& file) {
	Shot shot           = file.shot;
	shot.render.samples = stillFrames;
	shot.render.batch   = 2;
	return SequenceSetup {
		.shot         = shot,
		.lens         = lensOf(shot.camera, shot.render),
		.preparations = testPreparations(defaultPreparations()),
	};
}

struct SequenceFrame {
	const SequenceScene& scene;
	const SequenceSetup& setup;
	const Lens& lens;
	std::string execution;
};

static FrameInput sequenceFrameInput(const SequenceFrame& frame, const Observing& observing) {
	return FrameInput {
		.geometry       = frame.scene.geometry,
		.looks          = frame.scene.file.looks,
		.lighting       = frame.scene.file.lighting,
		.shot           = frame.setup.shot,
		.lens           = frame.lens,
		.transport      = testPlugin("transport/paths"),
		.transportWorld = &frame.scene.paths,
		.preparations   = frame.setup.preparations,
		.stopping       = testPlugin("stopping/fixed_count"),
		.execution      = frame.execution,
		.threads        = 4,
		.observing      = observing,
	};
}

static Framed sequenceFramed(const SequenceFrame& frame, const FrameStep& step, const History& history) {
	const Observing observing = noObserving();
	return framedBy(sequenceFrameInput(frame, observing), step, history);
}

struct StillSequence {
	Framed last;
	FrameStep step;
};

static StillSequence stillSequence(const SequenceFrame& frame) {
	const StepQuery query = {
		.lens   = frame.lens,
		.change = Change::None,
	};

	FrameStep step = firstStep(query);
	Framed stepped = sequenceFramed(frame, step, emptyHistory());
	for (int f = 1; f < stillFrames; ++f) {
		step    = nextStep(step, query);
		stepped = sequenceFramed(frame, step, stepped.history);
	}
	return StillSequence {
		.last = stepped,
		.step = step,
	};
}

static bool sameImage(const Image& a, const Image& b) {
	return a.width == b.width && a.height == b.height && a.rgb.size() == b.rgb.size() && sameBytes(a.rgb.data(), b.rgb.data(), a.rgb.size() * sizeof(float));
}

static bool sameGuideRow(const GuideRow& a, const GuideRow& b) {
	const bool sized = a.heads.size() == b.heads.size() && a.lumps.size() == b.lumps.size();
	return sized && sameBytes(a.heads.data(), b.heads.data(), a.heads.size() * sizeof(PackedGuide)) && sameBytes(a.lumps.data(), b.lumps.data(), a.lumps.size() * sizeof(PackedLump));
}

static const HighlightGuides& guidesOf(History history) {
	return highlightGuidesState(history.states);
}

static History detachedHistory(History history) {
	States kept                          = std::move(history.states);
	history.states                       = States { .held = {} };
	highlightGuidesState(history.states) = highlightGuidesState(kept);
	skyChartState(history.states)        = skyChartState(kept);
	glowCellsState(history.states)       = glowCellsState(kept);
	mirrorBallsState(history.states)     = mirrorBallsState(kept);
	carriedLightState(history.states)    = carriedLightState(kept);
	return history;
}

static bool guidesAnything(const History& history) {
	for (const GuideRow& row : guidesOf(history).rows) {
		if (!row.heads.empty()) {
			return true;
		}
	}
	return false;
}

static bool sameGuides(const History& a, const History& b) {
	const HighlightGuides& x = guidesOf(a);
	const HighlightGuides& y = guidesOf(b);
	if (x.width != y.width || x.heads != y.heads || x.rows.size() != y.rows.size()) {
		return false;
	}
	for (std::size_t k = 0; k < x.rows.size(); ++k) {
		if (!sameGuideRow(x.rows[k], y.rows[k])) {
			return false;
		}
	}
	return true;
}

static bool startedOver(const std::vector<PixelSum>& estimates) {
	for (const PixelSum& estimate : estimates) {
		if (estimate.taken != 1) {
			return false;
		}
	}
	return !estimates.empty();
}

static Lens movedLens(const Lens& lens) {
	Lens moved = lens;
	moved.eye  = moved.eye + moved.right * 0.05;
	return moved;
}

static Framed movedStep(const SequenceFrame& frame, const StillSequence& still) {
	const Lens moved = movedLens(frame.lens);

	const StepQuery query = {
		.lens   = moved,
		.change = Change::None,
	};

	const SequenceFrame next = {
		.scene     = frame.scene,
		.setup     = frame.setup,
		.lens      = moved,
		.execution = frame.execution,
	};

	return sequenceFramed(next, nextStep(still.step, query), detachedHistory(still.last.history));
}

static double sequenceDistance(const Image& a, const Image& b) {
	double squares = 0;
	for (std::size_t k = 0; k < a.rgb.size(); ++k) {
		squares += double(a.rgb[k] - b.rgb[k]) * double(a.rgb[k] - b.rgb[k]);
	}
	return std::sqrt(squares / double(a.rgb.size()));
}

static double sequenceMean(const Image& image) {
	double total = 0;
	for (const float value : image.rgb) {
		total += double(value);
	}
	return total / double(image.rgb.size());
}

static bool sequenceWithinNoise(const Framed& a, const Framed& b, double noise) {
	const double pixels = double(a.image.rgb.size()) / 3.0;
	const bool noisy    = sequenceDistance(a.image, b.image) <= 1.25 * noise;
	const bool unbiased = std::abs(sequenceMean(a.image) - sequenceMean(b.image)) <= 4.0 * noise / std::sqrt(pixels);
	const bool effort   = std::abs(a.samples - b.samples) <= 0.1 * a.samples;
	return a.image.rgb.size() == b.image.rgb.size() && noisy && unbiased && effort;
}

static Framed reseededStill(const SequenceFrame& frame) {
	SequenceSetup setup = frame.setup;
	setup.shot.render.seed += 1;

	const SequenceFrame other = {
		.scene     = frame.scene,
		.setup     = setup,
		.lens      = frame.lens,
		.execution = frame.execution,
	};

	const Observing observing = noObserving();
	return stillFrame(sequenceFrameInput(other, observing));
}

static SequenceSetup oneSampleSetup(const SequenceSetup& setup) {
	SequenceSetup single       = setup;
	single.shot.render.samples = 1;
	return single;
}

static void checkStillSequence(const char* path, const SequenceScene& scene) {
	const SequenceSetup setup  = sequenceSetup(scene.file);
	const SequenceSetup single = oneSampleSetup(setup);

	const SequenceFrame one = {
		.scene     = scene,
		.setup     = single,
		.lens      = setup.lens,
		.execution = "execution/single",
	};

	const SequenceFrame waves = {
		.scene     = scene,
		.setup     = single,
		.lens      = setup.lens,
		.execution = "execution/packets",
	};

	const SequenceFrame whole = {
		.scene     = scene,
		.setup     = setup,
		.lens      = setup.lens,
		.execution = "execution/packets",
	};

	const Observing observing   = noObserving();
	const Framed still          = stillFrame(sequenceFrameInput(whole, observing));
	const Framed again          = reseededStill(whole);
	const StillSequence byOne   = stillSequence(one);
	const StillSequence byWaves = stillSequence(waves);
	const double noise          = sequenceDistance(still.image, again.image);
	const bool same             = sequenceWithinNoise(still, byOne.last, noise) && sequenceWithinNoise(still, byWaves.last, noise);
	std::printf("sequence %s: %d still frames of one sample are %s one frame of %d samples, %.4g and %.4g apart at a noise of %.4g between two seeds\n", path, stillFrames, same ? "within noise of" : "apart from", stillFrames, sequenceDistance(still.image, byOne.last.image), sequenceDistance(still.image, byWaves.last.image), noise);
	check(noise > 0 && same, "frames of one sample on a still camera continue their estimates and show the one frame of as many samples within noise, with either Execution member");
	const Framed moved = movedStep(waves, byWaves);
	check(startedOver(moved.history.estimates) && !sameImage(moved.image, still.image), "a moved camera starts every pixel's estimate over");
	if (guidesAnything(byWaves.last.history)) {
		check(!sameGuides(moved.history, byWaves.last.history), "a moved camera surveys its guides again");
	}
}

static void checkSequenceScene(const char* path) {
	SceneFile file             = sceneOrExit(path);
	file.shot.render.width     = 48;
	file.shot.render.height    = 30;
	file.shot.render.samples   = 4;
	const TestTree tree        = testTree(file, 8);
	const ChosenMembers chosen = defaultChosen();

	const PathsWorld paths = {
		.features    = featuresOf(featureQueryOf(file, 1)),
		.smoothGlass = SmoothGlass::Exact,
		.sampling    = chosen.sampling,
		.strategies  = chosen.strategies,
	};

	const Geometry geometry = treeGeometry(file.scene, tree.tree);

	const SequenceScene scene = {
		.file     = file,
		.geometry = geometry,
		.paths    = paths,
	};

	checkStillSequence(path, scene);
}

static Lens flatLens(int width, int height) {
	return Lens {
		.eye      = { 0, 0, 0 },
		.forward  = { 0, 0, -1 },
		.right    = { 1, 0, 0 },
		.up       = { 0, 1, 0 },
		.reach    = 1,
		.aspect   = double(width) / double(height),
		.aperture = 0,
		.focus    = 1,
		.width    = width,
		.height   = height,
	};
}

static StepQuery stepQuery(const Lens& lens) {
	return StepQuery {
		.lens   = lens,
		.change = Change::None,
	};
}

static void checkSteps() {
	const Lens lens         = flatLens(8, 6);
	const Lens wider        = flatLens(10, 6);
	const Lens moved        = movedLens(lens);
	const FrameStep first   = firstStep(stepQuery(lens));
	const FrameStep same    = nextStep(first, stepQuery(lens));
	const FrameStep again   = nextStep(same, stepQuery(lens));
	const FrameStep resized = nextStep(again, stepQuery(wider));
	const FrameStep flown   = nextStep(again, stepQuery(moved));
	check(same.change == Change::None && same.still == 1 && again.still == 2, "the same lens changes nothing and the still frames grow");
	check(flown.change == Change::Moved && flown.still == 0, "a moved camera is a Moved change");
	check(changedBy(resized.change, Change::Cut), "a new size is a Cut");
}

void checkSequence() {
	checkSteps();
	checkSequenceScene("scenes/chess-board.sdf");
	checkSequenceScene("scenes/gallery.sdf");
}

}
