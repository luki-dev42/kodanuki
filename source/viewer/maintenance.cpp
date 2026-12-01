#include "viewer/maintenance.h"
#include "plugins/geometry/tree/lazy.h"
#include "viewer/scene_view.h"

#include <chrono>
#include <mutex>

namespace kodanuki::viewer {

using Clock = std::chrono::steady_clock;

constexpr int maintenanceAfterMoving = 2;
constexpr int maintenanceAtLeast     = 30;

SceneLoad noLoad() {
	return SceneLoad {
		.loaded = false,
		.error  = "",
		.kept   = true,
	};
}

MaintenanceResult idleResult() {
	return MaintenanceResult {
		.load             = noLoad(),
		.reloaded         = false,
		.prepared         = {},
		.newTops          = false,
		.tops             = noTops(),
		.milliseconds     = 0,
		.loadMilliseconds = 0,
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
		.pendingSet       = {},
		.place            = place,
		.reloadWanted     = false,
		.loadedTime       = time,
		.milliseconds     = {},
		.loadMilliseconds = {},
	};
}

void writtenLeaves(SceneView& view) {
	Link& link       = *view.link;
	const Tree& tree = link.built->tree;
	const std::lock_guard held(tree.growth->lock);
	writeTileMaterials(view.buffers, link.leaves, readTileMaterials(link.leaves, tree));
	writeSlotLast(view.buffers, link.leaves, readSlotLast(link.leaves, tree));
}

MaintenanceResult maintained(SceneView& view, const MaintenanceOrder& order) {
	Link& link = *view.link;
	waitForBuilds(link);
	const Clock::time_point began = Clock::now();
	const SceneLoad load          = order.load ? loadedAgain(link, order.time) : noLoad();
	const Camera readied          = order.followsScene && load.loaded ? link.file.shot.camera : order.view;
	MaintenanceResult result      = {
		.load             = load,
		.reloaded         = order.reload,
		.prepared         = readied,
		.newTops          = false,
		.tops             = noTops(),
		.milliseconds     = 0,
		.loadMilliseconds = order.load ? std::chrono::duration<double, std::milli>(Clock::now() - began).count() : 0,
	};
	if (load.kept) {
		preparedLink(link, readied, order.moved || load.loaded);
		writtenLeaves(view);
		const Tree& tree = link.built->tree;
		const std::lock_guard held(tree.growth->lock);
		result.newTops = load.loaded || topsChanged(view.tops, tree);
		result.tops    = result.newTops ? madeTops(tree, link.file.scene) : noTops();
	}
	result.milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
	return result;
}

void startedMaintenance(SceneView& view, const MaintenanceOrder& order) {
	Maintenance& maintenance = view.maintenance;
	maintenance.done         = false;
	maintenance.thread       = std::thread([&view, order]() {
		view.maintenance.result = maintained(view, order);
		view.maintenance.done   = true;
	});
}

void tookMaintenance(SceneView& view) {
	Maintenance& maintenance = view.maintenance;
	maintenance.thread.join();
	maintenance.done = false;
	maintenance.milliseconds.push_back(maintenance.result.milliseconds);
	if (maintenance.result.loadMilliseconds > 0) {
		maintenance.loadMilliseconds.push_back(maintenance.result.loadMilliseconds);
	}
	const bool kept = maintenance.result.load.kept;
	takenScene(view, maintenance.result);
	maintenance.place        = treePlace(view.link->built->tree);
	maintenance.prepared     = maintenance.result.prepared;
	maintenance.first        = maintenance.first || !kept;
	maintenance.result       = idleResult();
	const AskedNodes pending = {
		.count    = std::uint32_t(maintenance.pending.size()),
		.standIns = 0,
		.nodes    = kept ? maintenance.pending : std::vector<std::uint32_t> {},
		.near     = 0,
	};
	maintenance.pending.clear();
	maintenance.pendingSet.clear();
	queueAsks(*view.link, pending);
}

void finishMaintenance(SceneView& view) {
	if (view.maintenance.thread.joinable()) {
		tookMaintenance(view);
	}
}

void keptPending(Maintenance& maintenance, const AskedNodes& asks) {
	for (const std::uint32_t node : asks.nodes) {
		if (maintenance.pendingSet.insert(node).second) {
			maintenance.pending.push_back(node);
		}
	}
}

bool sameView(const Camera& a, const Camera& b) {
	return a.eye.x == b.eye.x && a.eye.y == b.eye.y && a.eye.z == b.eye.z && a.target.x == b.target.x && a.target.y == b.target.y && a.target.z == b.target.z && a.fov == b.fov;
}

bool loadDue(const SceneView& view, double time) {
	return view.maintenance.reloadWanted || (view.scene.timed && view.scene.error.empty() && time != view.maintenance.loadedTime);
}

bool maintenanceDue(const SceneView& view, const TreeStep& step, bool moved) {
	const Maintenance& maintenance = view.maintenance;
	const bool afterMoving         = moved && maintenance.framesSince >= maintenanceAfterMoving;
	return step.forced || maintenance.first || afterMoving || maintenance.framesSince >= maintenanceAtLeast || loadDue(view, step.time);
}

void beganMaintenance(SceneView& view, const TreeStep& step, bool moved) {
	Maintenance& maintenance     = view.maintenance;
	const MaintenanceOrder order = {
		.view         = shownCamera(view, step),
		.followsScene = !step.flown.has_value(),
		.moved        = moved,
		.load         = loadDue(view, step.time),
		.reload       = view.maintenance.reloadWanted,
		.time         = step.time,
	};
	droppedQueue(*view.link);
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

void writtenFrame(const SceneView& view, const Camera& camera) {
	const FrameInput input = {
		.place     = view.maintenance.place,
		.camera    = camera,
		.sun       = view.scene.sun,
		.tops      = view.tops,
		.materials = view.scene.materials,
	};
	writeFrameBlock(view.buffers, view.link->built->tree, input);
}

Camera shownCamera(const SceneView& view, const TreeStep& step) {
	return step.flown.value_or(view.scene.camera);
}

AskedNodes keptWhileMaintained(SceneView& view, const TreeStep& step, const AskedNodes& asks) {
	setViewed(*view.link, shownCamera(view, step));
	keptPending(view.maintenance, asks);
	writtenFrame(view, shownCamera(view, step));
	return asks;
}

AskedNodes steppedTree(SceneView& view, const TreeStep& step) {
	Maintenance& maintenance = view.maintenance;
	const AskedNodes asks    = readAsks(view.buffers, view.options.near);
	clearAsks(view.buffers);
	if (maintenance.thread.joinable() && !maintenance.done) {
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
