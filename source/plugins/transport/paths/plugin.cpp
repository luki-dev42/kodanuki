#include "plugins/transport/paths/plugin.h"

#include "core/render.h"
#include "plugins/transport/paths/paths.h"

#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace kodanuki {

static_assert(std::is_trivially_copyable_v<Finish>, "what the kernels read is plain data");
static_assert(std::is_trivially_copyable_v<Lamp>, "what the kernels read is plain data");
static_assert(std::is_trivially_copyable_v<GradientSky>, "what the kernels read is plain data");

struct PathsCounts {
	std::atomic<std::uint64_t> arrivals;
	std::atomic<std::uint64_t> lines;
};

static PathsCounts& pathsCounts() {
	static PathsCounts counts = {
		.arrivals = 0,
		.lines    = 0,
	};

	return counts;
}

static State* pathsState(Renderer& renderer) {
	for (State& state : renderer.states.held) {
		if (state.name == "transport/paths") {
			return &state;
		}
	}
	renderer.states.held.push_back(State { .name = "transport/paths", .data = nullptr });
	return &renderer.states.held.back();
}

static void pathsWorldOpened(Renderer& renderer) {
	State* state = pathsState(renderer);
	state->data  = nullptr;
	state->data  = std::make_shared<PathsWorld>(pathsWorldOf(renderer.file, renderer.options.choices));
}

static Tracing frameTracing(const TransportFrame& frame, const PathsFrame& opened) {
	const PathsWorld& world = pathsWorld(frame.world);
	return Tracing {
		.geometry   = frame.geometry,
		.scene      = frame.geometry.scene,
		.looks      = frame.looks,
		.materials  = opened.materials,
		.lights     = opened.lights,
		.lens       = frame.lens,
		.sampling   = opened.sampling,
		.strategies = opened.strategies,
		.features   = world.features,
		.portals    = opened.portals,
		.limits     = transportLimits(frame.shot.render),
		.seed       = std::uint64_t(frame.shot.render.seed),
	};
}

static std::shared_ptr<void> pathsFrameOpened(const TransportFrame& frame) {
	const PathsWorld& world = pathsWorld(frame.world);
	const Sampling sampling = preparedSampling(world.sampling, frame.states);
	const Lights lights     = lightsOf(frame.lighting);

	const PathsFrame start = {
		.materials  = featuredMaterials(world.features, materialsOf(frame.looks, world.smoothGlass), world.smoothGlass),
		.lights     = lights,
		.sampling   = sampling,
		.strategies = preparedStrategies(world.strategies, lights, sampling),
		.portals    = portalsOf(frame.geometry.scene, frame.looks, frame.leads),
		.tracing    = std::nullopt,
	};

	std::shared_ptr<PathsFrame> opened = std::make_shared<PathsFrame>(start);
	opened->tracing.emplace(frameTracing(frame, *opened));
	return opened;
}

static std::shared_ptr<void> pathsWorkerOpened() {
	std::shared_ptr<PathsWorker> held = std::make_shared_for_overwrite<PathsWorker>();
	for (std::uint32_t slot = 0; slot < std::uint32_t(poolCapacity); ++slot) {
		guideForgotten(held->walks[slot].companions.guide);
		held->walks[slot].lead = slot;
	}
	return held;
}

static Answer takenAnswer(Worker& worker, std::uint32_t slot) {
	worker.pool.answered[slot] = 0;
	return Answer {
		.hit       = worker.pool.hits[slot],
		.registers = worker.registers,
		.leads     = leadsOf(worker),
	};
}

static const Tracing& walkTracing(const Renderer& renderer, const Walk& walk) {
	const std::uint32_t world = walk.phase == WalkPhase::Leading ? 0 : walk.path.world;
	return tracingOf(worldOf(renderer, world).drawing.transported.get());
}

static void slotArrived(const Renderer& renderer, Worker& worker, std::uint32_t slot) {
	Walk& walk             = walksOf(worker)[slot];
	const Tracing& tracing = walkTracing(renderer, walk);
	if (walk.phase == WalkPhase::Leading) {
		walkArrived(tracing, walk, takenAnswer(worker, slot));
		waitingSlot(tracing, slot, worker);
		return;
	}
	const std::uint32_t entered = walk.path.portals;
	walkArrived(tracing, walk, takenAnswer(worker, slot));
	const Tracing& onward = walkTracing(renderer, walk);
	if (walk.path.portals != entered) {
		walkEmerged(onward, walk, worker.registers);
	}
	waitingSlot(onward, slot, worker);
}

static void pathsArrived(const Renderer& renderer, Worker& worker) {
	const Pool& pool      = worker.pool;
	std::uint64_t arrived = 0;
	for (std::uint32_t slot = 0; slot < std::uint32_t(pool.capacity); ++slot) {
		if (pool.answered[slot] != 0 && (pool.phases[slot] == WalkPhase::Flying || pool.phases[slot] == WalkPhase::Leading)) {
			slotArrived(renderer, worker, slot);
			arrived += 1;
		}
	}
	pathsCounts().arrivals.fetch_add(arrived, std::memory_order_relaxed);
}

static void pathsConnected(const Renderer& renderer, Worker& worker) {
	Walk* walks            = walksOf(worker);
	const Pool& pool       = worker.pool;
	std::uint64_t answered = 0;
	for (std::uint32_t slot = 0; slot < std::uint32_t(pool.capacity); ++slot) {
		if (pool.answered[slot] != 0 && pool.phases[slot] == WalkPhase::Lighting) {
			const Tracing& tracing = walkTracing(renderer, walks[slot]);
			lineAnswered(tracing, walks[slot], takenAnswer(worker, slot));
			waitingSlot(tracing, slot, worker);
			answered += 1;
		}
	}
	pathsCounts().lines.fetch_add(answered, std::memory_order_relaxed);
}

static void pathsScattered(const Renderer& renderer, Worker& worker) {
	Walk* walks      = walksOf(worker);
	const Pool& pool = worker.pool;
	for (std::uint32_t slot = 0; slot < std::uint32_t(pool.capacity); ++slot) {
		if (pool.phases[slot] == WalkPhase::Scattering) {
			const Tracing& tracing = walkTracing(renderer, walks[slot]);
			scatteredFrom(tracing, walks[slot]);
			waitingSlot(tracing, slot, worker);
		}
	}
}

static void pathsStarted(const Renderer& renderer, Worker& worker, std::uint32_t slot) {
	const Tracing& tracing = tracingOf(renderer.drawing.transported.get());
	walkRestarted(tracing, worker.pool.samples[slot], walksOf(worker)[slot]);
	waitingSlot(tracing, slot, worker);
}

static Colour pathsBranched(const Renderer& renderer, Worker& worker, std::uint32_t slot) {
	Walk* walks                  = walksOf(worker);
	const Walk& stem             = walks[slot];
	const Tracing& tracing       = walkTracing(renderer, stem);
	const std::uint32_t branches = stem.path.numbers.branches;
	const Colour shared          = sharedColour(stem);
	for (std::uint32_t k = branches; k-- > 0;) {
		branchedFrom(tracing, stem, stem.path.numbers.index + k, walks[slot + k]);
	}
	for (std::uint32_t k = 0; k < branches; ++k) {
		waitingSlot(tracing, slot + k, worker);
	}
	return shared;
}

static Colour pathsColour(const Worker& worker, std::uint32_t slot) {
	return walkColour(walksOf(worker)[slot]);
}

static bool pathsWalkBranched(const Worker& worker, std::uint32_t slot) {
	return walksOf(worker)[slot].path.branched;
}

static std::vector<Counter> pathsPublished(const Renderer& renderer) {
	const double walks = double(sizeof(PathsWorker)) * double(renderer.options.choices.threads);
	return {
		Counter { .name = "arrivals", .value = double(pathsCounts().arrivals.load()) },
		Counter { .name = "lines", .value = double(pathsCounts().lines.load()) },
		Counter { .name = "bytes.walks", .value = walks },
	};
}

Plugin transportPathsPlugin() {
	Hooks hooks         = noHooks();
	hooks.openWorld     = pathsWorldOpened;
	hooks.openFrame     = pathsFrameOpened;
	hooks.openWorker    = pathsWorkerOpened;
	hooks.arriveAtHits  = pathsArrived;
	hooks.connectLights = pathsConnected;
	hooks.scatterWalks  = pathsScattered;
	hooks.startWalk     = pathsStarted;
	hooks.branchWalks   = pathsBranched;
	hooks.walkColour    = pathsColour;
	hooks.walkBranched  = pathsWalkBranched;
	hooks.published     = pathsPublished;
	return Plugin {
		.name   = "transport/paths",
		.point  = Point::Transport,
		.effect = Effect::Exact,
		.hooks  = hooks,
		.reads  = Reads::Nothing,
		.after  = {},
	};
}

} // namespace kodanuki
