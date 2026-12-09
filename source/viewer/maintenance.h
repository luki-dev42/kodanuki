#pragma once

#include "sdf/scene.h"
#include "viewer/builders.h"
#include "viewer/link.h"
#include "viewer/tops.h"
#include "viewer/upload.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace kodanuki::viewer {

struct SceneView;

/**
 * What the main thread knows of the scene as last loaded: what it reads
 * each frame without touching the link while a maintenance runs.
 */
struct SceneShown {
	/**
	 * The scene's camera at the time it was loaded.
	 */
	Camera camera;
	/**
	 * The scene's clip; a duration of 0 for a still.
	 */
	Clip clip;
	/**
	 * Whether the scene reads `time`: a clip's frame then loads it again
	 * at the frame's time.
	 */
	bool timed;
	/**
	 * The sun the passes see.
	 */
	SunLight sun;
	/**
	 * The lamps the passes see besides the sun.
	 */
	std::vector<LampRecord> lamps;
	/**
	 * The scene's grade, which the shown bytes take.
	 */
	Grade grade;
	/**
	 * How many materials the scene has.
	 */
	std::uint32_t materials;
	/**
	 * The last load's error, empty while the scene as shown loaded.
	 */
	std::string error;
};

/**
 * What a maintenance is started for.
 */
struct MaintenanceOrder {
	/**
	 * The frame's camera the tree is readied for.
	 */
	Camera view;
	/**
	 * Whether that camera is the scene's: a load then readies the tree
	 * for the camera it brings instead.
	 */
	bool followsScene;
	/**
	 * Whether the camera moved since the last maintenance.
	 */
	bool moved;
	/**
	 * Whether the scene file is loaded again first.
	 */
	bool load;
	/**
	 * Whether that load is a reload (R, or the file changed) rather than
	 * a clip frame's.
	 */
	bool reload;
	/**
	 * The time it is loaded at.
	 */
	double time;
};

/**
 * What a maintenance left for the main thread to take.
 */
struct MaintenanceResult {
	/**
	 * What the load brought; loaded false where none ran.
	 */
	SceneLoad load;
	/**
	 * Whether the load was a reload.
	 */
	bool reloaded;
	/**
	 * The camera the tree was readied for.
	 */
	Camera prepared;
	/**
	 * Whether `tops` holds new tops.
	 */
	bool newTops;
	/**
	 * The new tops, where `newTops` says so.
	 */
	Tops tops;
	/**
	 * How long it took, in milliseconds, its wait for the builders left
	 * out.
	 */
	double milliseconds;
	/**
	 * How long its load and the tree's follow took, in milliseconds; 0
	 * where none ran.
	 */
	double loadMilliseconds;
	/**
	 * How many refined nodes the tree held after it, not ready to fold.
	 */
	std::size_t heldForwards;
	/**
	 * The refined nodes it found ready (readyForwards()), which the main
	 * thread folds into their place when it takes this.
	 */
	std::vector<std::uint32_t> ready;
};

/**
 * The tree's work between frames, on a thread of its own while the GPU
 * goes on drawing the tree as it stands: it holds the builders, their
 * queue kept (and the asks that come meanwhile), waits for the nodes
 * being built, and lets the builders go on once the tree is readied for
 * the view, while it reads the leaves and the tops; so they never change
 * the tree at once. Its tree work runs on the tree's threads and the
 * builders' (`Growth::workers`).
 *
 * A load lands whole: the maintenance that loads the scene builds the
 * nodes the load touched again itself, in view (`builtTouched()`), and
 * the main thread folds them into their place all at once when it takes
 * the maintenance, with the load's scene, camera and tops; the old
 * version shows until then. No load begins while a maintenance runs, so
 * a clip's next load is of the time the frame shows by then, and a clip
 * the tree cannot keep up with skips frames.
 *
 * A maintenance is due on the first frame, two frames after the camera
 * moved, after 30 frames, and when the scene is to be loaded again (a
 * reload, or a new clip frame of a scene that reads `time`, unless its
 * last load failed); a headless run that waits has one every frame,
 * and takes it at once.
 */
struct Maintenance {
	/**
	 * The thread of the maintenance that runs, if one does.
	 */
	std::thread thread;
	/**
	 * Whether that thread is done, its result not yet taken.
	 */
	std::atomic<bool> done;
	/**
	 * What the thread left.
	 */
	MaintenanceResult result;
	/**
	 * The camera the tree was last readied for.
	 */
	Camera prepared;
	/**
	 * Whether no maintenance has run yet.
	 */
	bool first;
	/**
	 * Frames since the last maintenance began.
	 */
	int framesSince;
	/**
	 * Whether every maintenance is taken at once (a headless run that
	 * waits).
	 */
	bool synchronous;
	/**
	 * The asks kept while a maintenance runs, each once, but those met
	 * near (`pendingNear`).
	 */
	std::vector<std::uint32_t> pending;
	/**
	 * The asks kept while a maintenance runs that were met near
	 * (AskedNodes::near), each once: they go ahead again once it is
	 * taken.
	 */
	std::vector<std::uint32_t> pendingNear;
	/**
	 * The nodes in `pending` and `pendingNear`.
	 */
	std::unordered_set<std::uint32_t> pendingSet;
	/**
	 * Where the tree stood when the last maintenance was taken, which the
	 * frame block reads.
	 */
	TreePlace place;
	/**
	 * Whether the scene file is to be loaded again at the next
	 * maintenance (R, or the file changed).
	 */
	bool reloadWanted;
	/**
	 * The time the scene was last loaded at.
	 */
	double loadedTime;
	/**
	 * The milliseconds of each maintenance taken.
	 */
	std::vector<double> milliseconds;
	/**
	 * The milliseconds of each load of the scene and its follow.
	 */
	std::vector<double> loadMilliseconds;
	/**
	 * How many refined nodes the tree held after the last maintenance
	 * taken, not folded yet.
	 */
	std::size_t heldForwards;
};

/**
 * What a frame asks of the tree's step.
 */
struct TreeStep {
	/**
	 * The flight's camera, or none where the scene's camera shows.
	 */
	std::optional<Camera> flown;
	/**
	 * The scene's time the frame shows (a clip frame's).
	 */
	double time;
	/**
	 * Whether a maintenance runs and is taken now, whatever is due.
	 */
	bool forced;
};

/**
 * Return the camera a frame shows: the flight's, else the scene's as
 * last taken. After the frame's tree step it is the camera of the
 * frame's time wherever that step took the frame's load.
 *
 * @param view The scene view.
 * @param step The frame's step.
 */
Camera shownCamera(const SceneView& view, const TreeStep& step);

/**
 * Return a maintenance that has not run, for a tree as it stands.
 *
 * @param place Where the tree stands.
 * @param synchronous Whether every maintenance is taken at once.
 * @param time The time the scene was loaded at.
 */
Maintenance freshMaintenance(const TreePlace& place, bool synchronous, double time);

/**
 * Do the tree's step of a frame, between frames: read and clear the
 * last frame's asks; while a maintenance runs, keep them for after it;
 * else take a maintenance that is done, then start one where one is
 * due (the builders held, their queue kept) or queue the asks for the builders; then write the frame block
 * for the camera the frame shows (`shownCamera()`). Return the asks
 * read.
 *
 * A maintenance that left refined nodes to fold is taken once no node
 * is being built: the builders are held and waited for 2 ms at most,
 * and where one still builds, the take waits for the next frame, the
 * builders held until then. The fold is on this thread, between
 * frames, so nothing waits for a frame the GPU draws.
 *
 * @param view The scene view.
 * @param step The frame's camera and time.
 */
AskedNodes steppedTree(SceneView& view, const TreeStep& step);

/**
 * Wait for a running maintenance and take what it left, folding the
 * refined nodes it found ready once no node is being built.
 *
 * @param view The scene view.
 */
void finishMaintenance(SceneView& view);

}
