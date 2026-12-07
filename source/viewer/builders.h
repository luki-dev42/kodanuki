#pragma once

#include "math/vector.h"
#include "plugins/geometry/tree/cut.h"
#include "plugins/geometry/tree/tree.h"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace kodanuki::viewer {

struct Link;

/**
 * Where a queued node waits, first taken first.
 */
enum class Waiting : std::uint8_t {
	/**
	 * In `Builders::queue`.
	 */
	Asked,
	/**
	 * In `Builders::chased`.
	 */
	Chased,
	/**
	 * In `Builders::shadowed`.
	 */
	Shadowed,
	/**
	 * In `Builders::prefetch`.
	 */
	Prefetched,
};

/**
 * The threads that build the nodes the GPU asks for, and their queues.
 *
 * An item is a node (bit 31 set where a sharp ray asked for it) and, in
 * bits 32 and up, how many levels of its children in view are built
 * after it. The asks of camera rays come first, then the nodes of held
 * refined nodes' closures in view (`chased`), then the asks of shadow
 * rays (`shadowed`), then the prefetches: a built node's children in
 * view. A shadow ask passed over three times is taken next, so shadow
 * asks are not starved while camera rays ask on. Everything here is
 * under `lock`.
 */
struct Builders {
	/**
	 * Held while the queues and counts are read or written.
	 */
	std::mutex lock;
	/**
	 * Wakes the builders when items come or the link closes.
	 */
	std::condition_variable wake;
	/**
	 * Wakes those waiting for the builders to run dry.
	 */
	std::condition_variable drained;
	/**
	 * The asks of camera rays, first first.
	 */
	std::deque<std::uint64_t> queue;
	/**
	 * The unbuilt nodes in view below a finer node that is not shown yet,
	 * by their cell's distance from the eye, nearest first: taken when no
	 * ask waits, ahead of the prefetches, so a held refined node's
	 * closure in view is built and it may be folded.
	 */
	std::multimap<double, std::uint64_t> chased;
	/**
	 * The asks of shadow rays, first first.
	 */
	std::deque<std::uint64_t> shadowed;
	/**
	 * How many items were taken since a shadow ask was, while one waited.
	 */
	int passedShadows;
	/**
	 * The prefetches, taken when nothing else waits.
	 */
	std::deque<std::uint64_t> prefetch;
	/**
	 * The nodes queued or being built (bit 31 set for a sharp one), each
	 * once, and where they wait; an ask for a prefetched node takes it
	 * to its ask's queue.
	 */
	std::unordered_map<std::uint32_t, Waiting> queued;
	/**
	 * How many builders build a node now.
	 */
	int busy;
	/**
	 * Whether a maintenance holds the builders: they take no item, and
	 * what is queued waits for them.
	 */
	bool paused;
	/**
	 * Whether the link closes: the builders stop.
	 */
	bool closing;
	/**
	 * The threads.
	 */
	std::vector<std::thread> threads;
};

/**
 * The asks the GPU wrote in a frame, nearest first.
 */
struct AskedNodes {
	/**
	 * How many it asked for, those past the buffer's capacity among them.
	 */
	std::uint32_t count;
	/**
	 * How many pixels showed a node not built yet.
	 */
	std::uint32_t standIns;
	/**
	 * The nodes it asked for (bit 31 set for a sharp ray), by the ray's t
	 * where it met them, nearest first.
	 */
	std::vector<std::uint32_t> nodes;
	/**
	 * How many of the first were met within 1000 m: they go ahead of
	 * every ask queued before.
	 */
	std::size_t near;
};

/**
 * The frame's view as the five planes of its pyramid from the eye,
 * widened by a tenth each way: a box is in view where it reaches inside
 * each of them.
 */
struct ViewPyramid {
	/**
	 * The eye.
	 */
	math::Vector eye;
	/**
	 * The planes' normals, pointing inside: forward, then the four
	 * sides.
	 */
	std::array<math::Vector, 5> sides;
};

/**
 * Return builders with nothing queued and no threads.
 */
Builders idleBuilders();

/**
 * Start a link's builders. While a builder waits for an item, it counts
 * as one of the tree's idle threads (`Growth::idle`), so a node near the
 * root, or a node's tiles, may be built on that many more threads.
 *
 * @param link The link, which lives at least until closeLink().
 * @param count How many threads, at least one.
 */
void startBuilders(Link& link, int count);

/**
 * Stop a link's builders: what is queued is dropped, the nodes being
 * built are finished, and the threads end; they are stopped before the
 * tree is built anew and started again after it.
 *
 * @param link The link.
 */
void stopBuilders(Link& link);

/**
 * Take the item a builder builds next, counting the builder busy: an
 * ask, a chased node, a shadow ask, a prefetch, in that order, but a
 * shadow ask first where one was passed over three times.
 *
 * @param builders The builders, under their lock, something queued.
 */
std::uint64_t takenItem(Builders& builders);

/**
 * Queue the nodes a frame asked for, and return at once.
 *
 * A sharp ray's ask goes into the queue, in the order given, ahead of
 * every ask queued before; of the near ones, one already queued moves
 * up to its place among them, so new asks do not bury it. A shadow
 * ray's ask goes after the shadow asks queued before. An ask for a node
 * that waits further back (a chased node or a prefetch) is queued as a
 * new one. Each sharp ask builds two levels of its children in view
 * after it.
 *
 * @param link The link.
 * @param asked The asks, nearest first.
 */
void queueAsks(Link& link, const AskedNodes& asked);

/**
 * Queue nodes of held refined nodes' closures in view to be built as a
 * sharp ray would, each node once, nearest the frame's eye first, behind
 * the asks and ahead of the prefetches.
 *
 * @param link The link.
 * @param nodes The nodes.
 */
void queueChased(Link& link, const std::vector<std::uint32_t>& nodes);

/**
 * Queue nodes as prefetches: the items as they are, each node once.
 *
 * @param link The link.
 * @param items The items.
 */
void queuePrefetches(Link& link, const std::vector<std::uint64_t>& items);

/**
 * Wait until nothing is queued and no node is being built.
 *
 * @param link The link.
 */
void waitForBuilds(Link& link);

/**
 * Drop everything queued; the nodes being built go on (waitForBuilds()).
 *
 * @param link The link.
 */
void droppedQueue(Link& link);

/**
 * Hold the builders for a maintenance: they take no item until
 * resumeBuilders(), and what is queued keeps its place.
 *
 * @param link The link.
 */
void pauseBuilders(Link& link);

/**
 * Wait until no node is being built; what is queued may wait.
 *
 * @param link The link.
 */
void waitForBuilding(Link& link);

/**
 * Let held builders take items again.
 *
 * @param link The link.
 */
void resumeBuilders(Link& link);

/**
 * Return whether a node a frame asked for is still to be built: an
 * unbuilt node (or, for a sharp ray, a loose one) that its parent's
 * branch slot or the root still names.
 *
 * @param link The link.
 * @param node The node.
 * @param sharp Whether a sharp ray asked for it.
 */
bool stillAsked(const Link& link, std::uint32_t node, bool sharp);

/**
 * Return whether a node is built: loose, fine or forwarded. Its state
 * is read as the builders publish it.
 *
 * @param tree The tree.
 * @param node The node, inside the tree's nodes.
 */
bool nodeBuilt(const Tree& tree, std::uint32_t node);

/**
 * Return the frame's view as a pyramid, read once.
 *
 * @param link The link, whose frame's view is read.
 */
ViewPyramid viewPyramid(Link& link);

/**
 * Return whether a box meets a view's pyramid.
 *
 * @param view The view.
 * @param box The box.
 */
bool boxInPyramid(const ViewPyramid& view, const Box& box);

}
