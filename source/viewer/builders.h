#pragma once

#include "plugins/geometry/tree/cut.h"
#include "plugins/geometry/tree/tree.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace kodanuki::viewer {

struct Link;

/**
 * The threads that build the nodes the GPU asks for, and their queues.
 *
 * An item is a node (bit 31 set where a sharp ray asked for it) and, in
 * bits 32 and up, how many levels of its children in view are built
 * after it. The asks of camera rays come first, then the prefetches: a
 * built node's children in view, and the nodes a shadow ray asked for.
 * Everything here is under `lock`.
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
	 * The prefetches, taken when no ask waits.
	 */
	std::deque<std::uint64_t> prefetch;
	/**
	 * The nodes queued or being built, each once.
	 */
	std::unordered_set<std::uint32_t> queued;
	/**
	 * How many builders build a node now.
	 */
	int busy;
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
 * Return builders with nothing queued and no threads.
 */
Builders idleBuilders();

/**
 * Start a link's builders.
 *
 * @param link The link, which lives at least until closeLink().
 * @param count How many threads, at least one.
 */
void startBuilders(Link& link, int count);

/**
 * Stop a link's builders: what is queued is dropped, the nodes being
 * built are finished, and the threads end.
 *
 * @param link The link.
 */
void stopBuilders(Link& link);

/**
 * Queue the nodes a frame asked for, and return at once.
 *
 * A sharp ray's ask goes into the queue, in the order given, ahead of
 * every ask queued before; of the near ones, one already queued moves
 * up to its place among them, so new asks do not bury it. A shadow
 * ray's ask goes after the prefetches. Each sharp ask builds two levels
 * of its children in view after it.
 *
 * @param link The link.
 * @param asked The asks, nearest first.
 */
void queueAsks(Link& link, const AskedNodes& asked);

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
 * Return whether a box meets the frame's view: the pyramid from the
 * eye, widened by a tenth each way.
 *
 * @param link The link, whose frame's view is read.
 * @param box The box.
 */
bool boxInView(Link& link, const Box& box);

}
