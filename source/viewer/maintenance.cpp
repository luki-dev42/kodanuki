#include "viewer/maintenance.h"
#include "plugins/geometry/tree/lazy.h"
#include "viewer/scene_view.h"

#include <chrono>
#include <mutex>

namespace kodanuki::viewer {

using Clock = std::chrono::steady_clock;

constexpr int maintenanceAfterMoving = 2;
constexpr int maintenanceAtLeast     = 30;
constexpr double foldWait            = 2;

static SceneLoad noLoad() {
	return SceneLoad {
		.loaded = false,
		.error  = "",
		.kept   = true,
	};
}

static MaintenanceResult idleResult() {
	return MaintenanceResult {
		.load             = noLoad(),
		.reloaded         = false,
		.prepared         = {},
		.newTops          = false,
		.tops             = noTops(),
		.milliseconds     = 0,
		.loadMilliseconds = 0,
		.heldForwards     = 0,
		.ready            = {},
	};
}

Maintenance freshMaintenance(const TreePlace& place, bool synchronous, double time) {
	return Maintenance {
		.thread           = {},
		.done             = false,
		.result           = idleResult(),
		.prepared         = {},
		.first            = true,
		.framesSince      = 0,
		.synchronous      = synchronous,
		.pending          = {},
		.pendingNear      = {},
		.pendingSet       = {},
		.place            = place,
		.reloadWanted     = false,
		.loadedTime       = time,
		.milliseconds     = {},
		.loadMilliseconds = {},
		.heldForwards     = 0,
	};
}

static void writtenLeaves(SceneView& view) {
	Link& link       = *view.link;
	const Tree& tree = link.built->tree;
	const std::lock_guard held(tree.growth->lock);
	writeTileWords(view.buffers, link.leaves, readTileWords(link.leaves, tree));
	writeSlotLast(view.buffers, link.leaves, readSlotLast(link.leaves, tree));
}

static MaintenanceResult maintained(SceneView& view, const MaintenanceOrder& order) {
	Link& link = *view.link;
	waitForBuilding(link);
	const Clock::time_point began = Clock::now();
	asideForwards(link);
	const std::vector<std::uint8_t> before   = order.load ? nodeStates(link) : std::vector<std::uint8_t> {};
	const SceneLoad load                     = order.load ? loadedAgain(link, order.time) : noLoad();
	const std::vector<std::uint32_t> touched = load.kept ? loosenedSince(link, before) : std::vector<std::uint32_t> {};
	const Camera readied                     = order.followsScene && load.loaded ? link.file.shot.camera : order.view;
	MaintenanceResult result = {
		.load             = load,
		.reloaded         = order.reload,
		.prepared         = readied,
		.newTops          = false,
		.tops             = noTops(),
		.milliseconds     = 0,
		.loadMilliseconds = order.load ? std::chrono::duration<double, std::milli>(Clock::now() - began).count() : 0,
		.heldForwards     = 0,
		.ready            = {},
	};
	if (load.kept) {
		preparedLink(link, readied, order.moved || load.loaded);
		builtTouched(link, touched);
		result.ready        = readyForwards(link);
		result.heldForwards = link.built->tree.growth->forwarded.size();
		resumeBuilders(link);
		writtenLeaves(view);
		const Tree& tree = link.built->tree;
		const std::lock_guard held(tree.growth->lock);
		result.newTops = load.loaded || topsChanged(view.tops, tree);
		result.tops    = result.newTops ? madeTops(tree, link.file.scene) : noTops();
	}
	result.milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
	return result;
}

static void startedMaintenance(SceneView& view, const MaintenanceOrder& order) {
	Maintenance& maintenance = view.maintenance;
	maintenance.done         = false;
	maintenance.thread       = std::thread([&view, order]() {
		view.maintenance.result = maintained(view, order);
		view.maintenance.done   = true;
	});
}

static std::vector<std::uint32_t> pendingAsks(const Maintenance& maintenance) {
	std::vector<std::uint32_t> nodes = maintenance.pendingNear;
	nodes.insert(nodes.end(), maintenance.pending.begin(), maintenance.pending.end());
	return nodes;
}

static void foldedReady(Link& link, const std::vector<std::uint32_t>& ready) {
	if (ready.empty()) {
		return;
	}
	pauseBuilders(link);
	waitForBuilding(link);
	foldForwards(link, ready);
	resumeBuilders(link);
}

static void tookMaintenance(SceneView& view) {
	Maintenance& maintenance = view.maintenance;
	maintenance.thread.join();
	maintenance.done = false;
	foldedReady(*view.link, maintenance.result.ready);
	maintenance.milliseconds.push_back(maintenance.result.milliseconds);
	if (maintenance.result.loadMilliseconds > 0) {
		maintenance.loadMilliseconds.push_back(maintenance.result.loadMilliseconds);
	}
	const bool kept = maintenance.result.load.kept;
	takenScene(view, maintenance.result);
	maintenance.place                      = treePlace(view.link->built->tree);
	maintenance.prepared                   = maintenance.result.prepared;
	maintenance.heldForwards               = maintenance.result.heldForwards;
	maintenance.first                      = maintenance.first || !kept;
	maintenance.result                     = idleResult();
	const std::vector<std::uint32_t> nodes = pendingAsks(maintenance);
	const AskedNodes pending               = {
		.count    = std::uint32_t(nodes.size()),
		.standIns = 0,
		.nodes    = kept ? nodes : std::vector<std::uint32_t> {},
		.near     = kept ? maintenance.pendingNear.size() : 0,
	};
	maintenance.pending.clear();
	maintenance.pendingNear.clear();
	maintenance.pendingSet.clear();
	queueAsks(*view.link, pending);
}

void finishMaintenance(SceneView& view) {
	if (view.maintenance.thread.joinable()) {
		tookMaintenance(view);
	}
}

static void keptPending(Maintenance& maintenance, const AskedNodes& asks) {
	for (std::size_t k = 0; k < asks.nodes.size(); ++k) {
		if (maintenance.pendingSet.insert(asks.nodes[k]).second) {
			(k < asks.near ? maintenance.pendingNear : maintenance.pending).push_back(asks.nodes[k]);
		}
	}
}

static bool sameView(const Camera& a, const Camera& b) {
	return a.eye.x == b.eye.x && a.eye.y == b.eye.y && a.eye.z == b.eye.z && a.target.x == b.target.x && a.target.y == b.target.y && a.target.z == b.target.z && a.fov == b.fov;
}

static bool loadDue(const SceneView& view, double time) {
	return view.maintenance.reloadWanted || (view.scene.timed && view.scene.error.empty() && time != view.maintenance.loadedTime);
}

static bool maintenanceDue(const SceneView& view, const TreeStep& step, bool moved) {
	const Maintenance& maintenance = view.maintenance;
	const bool afterMoving         = moved && maintenance.framesSince >= maintenanceAfterMoving;
	return step.forced || maintenance.first || afterMoving || maintenance.framesSince >= maintenanceAtLeast || loadDue(view, step.time);
}

static void beganMaintenance(SceneView& view, const TreeStep& step, bool moved) {
	Maintenance& maintenance     = view.maintenance;
	const MaintenanceOrder order = {
		.view         = shownCamera(view, step),
		.followsScene = !step.flown.has_value(),
		.moved        = moved,
		.load         = loadDue(view, step.time),
		.reload       = view.maintenance.reloadWanted,
		.time         = step.time,
	};
	pauseBuilders(*view.link);
	maintenance.prepared     = order.view;
	maintenance.first        = false;
	maintenance.framesSince  = 0;
	maintenance.loadedTime   = order.load ? step.time : maintenance.loadedTime;
	maintenance.reloadWanted = false;
	startedMaintenance(view, order);
	if (step.forced || maintenance.synchronous) {
		tookMaintenance(view);
	}
}

static void writtenFrame(const SceneView& view, const Camera& camera) {
	const FrameInput input = {
		.place      = view.maintenance.place,
		.camera     = camera,
		.sun        = view.scene.sun,
		.lamps      = view.scene.lamps,
		.grade      = view.scene.grade,
		.tops       = view.tops,
		.materials  = view.scene.materials,
		.frame      = view.options.upscale ? view.drawn : 0,
		.still      = view.history.still,
		.shadowRays = view.options.shadowRays,
	};
	writeFrameBlock(view.buffers, view.link->built->tree, input);
}

Camera shownCamera(const SceneView& view, const TreeStep& step) {
	return step.flown.value_or(view.scene.camera);
}

static AskedNodes keptWhileMaintained(SceneView& view, const TreeStep& step, const AskedNodes& asks) {
	setViewed(*view.link, shownCamera(view, step));
	keptPending(view.maintenance, asks);
	writtenFrame(view, shownCamera(view, step));
	return asks;
}

static bool landable(SceneView& view) {
	const Maintenance& maintenance = view.maintenance;
	if (!maintenance.done) {
		return false;
	}
	if (maintenance.result.ready.empty()) {
		return true;
	}
	pauseBuilders(*view.link);
	return buildingEnded(*view.link, foldWait);
}

AskedNodes steppedTree(SceneView& view, const TreeStep& step) {
	Maintenance& maintenance = view.maintenance;
	const AskedNodes asks    = readAsks(view.buffers, view.options.near);
	clearAsks(view.buffers);
	view.history.still       = asks.nodes.empty() ? view.history.still : 0;
	if (maintenance.thread.joinable() && !landable(view)) {
		return keptWhileMaintained(view, step, asks);
	}
	finishMaintenance(view);
	setViewed(*view.link, shownCamera(view, step));
	maintenance.framesSince += 1;
	const bool moved = maintenance.first || !sameView(shownCamera(view, step), maintenance.prepared);
	if (!maintenanceDue(view, step, moved)) {
		queueAsks(*view.link, asks);
		writtenFrame(view, shownCamera(view, step));
		return asks;
	}
	keptPending(maintenance, asks);
	beganMaintenance(view, step, moved);
	writtenFrame(view, shownCamera(view, step));
	return asks;
}

}
