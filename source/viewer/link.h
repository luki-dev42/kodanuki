#pragma once

#include "core/options.h"
#include "plugins/geometry/tree/world.h"
#include "sdf/scene.h"
#include "viewer/builders.h"
#include "viewer/leaves.h"
#include "viewer/options.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace kodanuki::viewer {

/**
 * The CPU side of the scene the viewer draws: the scene file as
 * kodanuki loads it, the tree that grows where the GPU's rays go, and
 * the threads that grow it.
 *
 * Threads and what they own:
 * - the main thread draws the frames (the GPU reads the tree's arrays
 *   where they lie while nodes are placed at their ends) and reads the
 *   GPU's asks;
 * - the builders (`Builders`) build the nodes the GPU asks for, and
 *   their children in view;
 * - one maintenance thread at a time (viewer/maintenance.h) loads the
 *   scene again, follows it and readies the tree for a view
 *   (`preparedLink()`), the builders idle meanwhile; it alone touches
 *   `file`, `built` and `geometry` then.
 *
 * The locks they share, and nothing else:
 * - `Builders::lock`: the builders' queues and counts;
 * - `viewLock`: `viewed`, the frame's view, which the builders read to
 *   choose the children in view;
 * - `drawing`: held by the main thread while the GPU draws a frame; the
 *   maintenance folds refined nodes into their place only under it;
 * - the tree's own lock (`Growth::lock`, reached as
 *   `built->tree.growth->lock`): held while a node or a tile is placed;
 *   the tile leaves and the slots' last leaves (`leaves`) are read and
 *   written under it.
 */
struct Link {
	/**
	 * The scene file's path.
	 */
	std::string path;
	/**
	 * The command line kodanuki's options are read from: the program,
	 * the path and the settings the viewer passes on.
	 */
	std::vector<std::string> words;
	/**
	 * The words' characters, which `options.arguments` points into.
	 */
	std::vector<char*> values;
	/**
	 * The options the tree is built with: the drawn size, the threads,
	 * the memory, and the viewer's tree choices (stale nodes kept unless
	 * a headless run waits, pages kept, the reserve, tile errors
	 * forgiven).
	 */
	Options options;
	/**
	 * The scene as last loaded, which the tree is built from; a load
	 * replaces it in place, so the tree's reference to its geometry
	 * holds.
	 */
	SceneFile file;
	/**
	 * The time `file` was loaded at.
	 */
	double time;
	/**
	 * The tree and its detail.
	 */
	std::optional<BuiltGeometry> built;
	/**
	 * The world the builders walk: the scene and the tree.
	 */
	std::optional<Geometry> geometry;
	/**
	 * The frame's width over its height, which the view's pyramid takes;
	 * the window's resize writes it while the builders read it.
	 */
	std::atomic<double> aspect;
	/**
	 * The frame's view, which orders the asks and chooses the children
	 * built ahead; under `viewLock`.
	 */
	Camera viewed;
	/**
	 * Held while `viewed` is read or written.
	 */
	std::mutex viewLock;
	/**
	 * The threads that build the nodes the GPU asks for.
	 */
	Builders builders;
	/**
	 * Held by the main thread while the GPU draws a frame: a refined
	 * node is folded into its place only between frames.
	 */
	std::mutex drawing;
	/**
	 * The refined nodes a maintenance holds aside, their finer nodes'
	 * closures in view not built yet: they stay out of the tree's
	 * forwards (Growth::forwarded) while the scene is loaded and followed
	 * and the tree readied, so nothing folds one unfinished, and go back
	 * to them after.
	 */
	std::vector<std::uint32_t> aside;
	/**
	 * The tile leaves' words and placements and the slots' last leaves,
	 * as the GPU reads them.
	 */
	Leaves leaves;
};

/**
 * What a load of the scene file at a time brought.
 */
struct SceneLoad {
	/**
	 * Whether the file loaded; else the old scene stays.
	 */
	bool loaded;
	/**
	 * The load's error, `file:line:column: message`, empty where it
	 * loaded.
	 */
	std::string error;
	/**
	 * Whether the tree followed the scene; where it could not, it must be
	 * built anew (`rebuiltLink()`) before anything walks it again.
	 */
	bool kept;
};

/**
 * Return the scene of a viewer's options, loaded at the still's time
 * (or 0), with its tree and the builders started; a scene with an error
 * prints it and exits 1.
 *
 * The scene's render block gives the drawn size unless the options
 * name one. The tree keeps stale nodes unless a headless run waits,
 * keeps its pages, reserves the options' megabytes and forgives tile
 * errors; the region is the scene's, and the reach is cut to nothing
 * (no `far`) when the tree is readied for a view.
 *
 * @param options The viewer's options.
 */
std::unique_ptr<Link> openedLink(const ViewerOptions& options);

/**
 * Stop the builders, dropping what they were asked; the tree stays
 * until the link goes.
 *
 * @param link The link.
 */
void closeLink(Link& link);

/**
 * Fold the refined nodes whose finer node's closure in view is built
 * into their place, between frames and under `drawing`, all at once, the
 * builders idle: the closure is every branch child of the finer node in
 * the frame's view (Link::viewed), and of each node below it so. The
 * others are held aside (Link::aside), without a timeout, and the
 * unbuilt nodes of their closures queued for the builders, nearest
 * first (queueChased()); every node the scan visits is stamped with the
 * tree's frame, so a held one is not forgotten meanwhile.
 *
 * @param link The link.
 */
void foldedForwards(Link& link);

/**
 * Ready the tree for a view between frames, the builders idle, after
 * foldedForwards(): the reach and the tiles follow the eye, and the tree
 * is readied for the view (`prepareTree()`); then the refined nodes held
 * aside go back to the tree's forwards. Return how many are held.
 *
 * @param link The link.
 * @param view The frame's camera.
 * @param moved Whether the camera moved or a shot begins.
 */
std::size_t preparedLink(Link& link, const Camera& view, bool moved);

/**
 * Load the scene file again at a time and have the tree follow it, the
 * builders idle; a file that fails keeps the old scene and gives its
 * error.
 *
 * The command line's settings apply again, and the drawn size stays
 * whatever the file names (`reloadedFile()`). The new scene takes over
 * what the tiles gathered (`carriedTiles()`); its shapes replace the old
 * ones only where they changed, and only then does the tree follow
 * them (`keptGeometry()`). Where it cannot, it is left as it is, and the
 * caller builds it anew (`rebuiltLink()`) once nothing reads its arrays.
 *
 * @param link The link.
 * @param time The time the file is loaded at.
 */
SceneLoad loadedAgain(Link& link, double time);

/**
 * Build the tree anew for the scene as loaded, with the old tree's
 * least tolerance, once neither the GPU nor the builders read the old
 * one: its arrays are new.
 *
 * @param link The link.
 */
void rebuiltLink(Link& link);

/**
 * Set the frame's view, which orders the asks and chooses the children
 * built ahead.
 *
 * @param link The link.
 * @param view The frame's camera.
 */
void setViewed(Link& link, const Camera& view);

/**
 * Return the frame's view.
 *
 * @param link The link.
 */
Camera viewedOf(Link& link);

}
