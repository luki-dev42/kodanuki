#include "viewer/builders.h"
#include "math/vector.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/tree.h"
#include "viewer/link.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace kodanuki::viewer {

constexpr std::uint32_t sharpBit   = 0x80000000u;
constexpr std::uint32_t nodeBits   = 0x7FFFFFFFu;
constexpr std::uint64_t aheadDepth = 2;
constexpr double viewMargin        = 1.1;

Builders idleBuilders() {
	return Builders {
		.lock     = {},
		.wake     = {},
		.drained  = {},
		.queue    = {},
		.prefetch = {},
		.queued   = {},
		.busy     = 0,
		.closing  = false,
		.threads  = {},
	};
}

const Tree& linkedTree(const Link& link) {
	return link.built->tree;
}

std::uint8_t nodeStateOf(const Tree& tree, std::uint32_t node) {
	return std::atomic_ref<const std::uint8_t>(tree.nodes[node].state).load(std::memory_order_acquire);
}

bool builtState(std::uint8_t state) {
	const NodeState node = NodeState(state);
	return node == NodeState::Loose || node == NodeState::Fine || node == NodeState::Forwarded;
}

bool nodeBuilt(const Tree& tree, std::uint32_t node) {
	return builtState(nodeStateOf(tree, node));
}

bool namedByParent(const Tree& tree, std::uint32_t node) {
	const NodeRecord& record = tree.growth->records[node];
	if (record.parent == noNode) {
		return tree.root.kind == CellKind::Branch && tree.root.payload == node;
	}
	if (record.parent >= tree.nodes.size() || !builtState(nodeStateOf(tree, record.parent))) {
		return false;
	}
	const PackedNode& parent = tree.nodes[record.parent];
	return slotKind(parent, record.slot) == CellKind::Branch && slotPayload(parent, record.slot) == node;
}

bool stillAsked(const Link& link, std::uint32_t node, bool sharp) {
	const Tree& tree = linkedTree(link);
	if (node >= tree.nodes.size() || node >= tree.growth->records.size()) {
		return false;
	}
	const NodeState state = NodeState(nodeStateOf(tree, node));
	if (state != NodeState::Unbuilt && !(sharp && state == NodeState::Loose)) {
		return false;
	}
	return namedByParent(tree, node);
}

double farthestAlong(const math::Vector& normal, const Box& box, const math::Vector& eye) {
	const double x = (normal.x > 0 ? box.axes[0].upper : box.axes[0].lower) - eye.x;
	const double y = (normal.y > 0 ? box.axes[1].upper : box.axes[1].lower) - eye.y;
	const double z = (normal.z > 0 ? box.axes[2].upper : box.axes[2].lower) - eye.z;
	return normal.x * x + normal.y * y + normal.z * z;
}

bool boxInView(Link& link, const Box& box) {
	const Camera view          = viewedOf(link);
	const math::Vector forward = math::normalized(view.target - view.eye);
	const math::Vector right   = math::normalized(math::cross(forward, view.up));
	const math::Vector up      = math::cross(right, forward);
	const double tallest       = std::tan(double(view.fov) / 2) * viewMargin;
	const double widest        = tallest * link.aspect;
	const math::Vector sides[] = {
		forward,
		forward * widest - right,
		forward * widest + right,
		forward * tallest - up,
		forward * tallest + up,
	};
	return std::ranges::all_of(sides, [&](const math::Vector& side) {
		return farthestAlong(side, box, view.eye) >= 0;
	});
}

std::vector<std::uint64_t> childrenInView(Link& link, std::uint32_t opened, std::uint64_t ahead) {
	const Tree& tree = linkedTree(link);
	std::vector<std::uint64_t> found;
	if (opened >= tree.nodes.size() || !builtState(nodeStateOf(tree, opened))) {
		return found;
	}
	const PackedNode& node = tree.nodes[opened];
	for (int slot = 0; slot < 64; ++slot) {
		const std::uint32_t child = slotKind(node, slot) == CellKind::Branch ? slotPayload(node, slot) : noNode;
		if (child >= tree.nodes.size() || NodeState(nodeStateOf(tree, child)) != NodeState::Unbuilt || !boxInView(link, nodeBox(tree, child))) {
			continue;
		}
		found.push_back(std::uint64_t(child) | sharpBit | (ahead << 32));
	}
	return found;
}

void queuePrefetches(Link& link, const std::vector<std::uint64_t>& items) {
	if (items.empty()) {
		return;
	}
	Builders& builders = link.builders;
	{
		const std::lock_guard held(builders.lock);
		for (const std::uint64_t item : items) {
			if (builders.queued.insert(std::uint32_t(item)).second) {
				builders.prefetch.push_back(item);
			}
		}
	}
	builders.wake.notify_all();
}

bool buildersIdle(const Builders& builders) {
	return builders.busy == 0 && builders.queue.empty() && builders.prefetch.empty();
}

bool itemWaits(const Builders& builders) {
	return builders.closing || !builders.queue.empty() || !builders.prefetch.empty();
}

std::uint64_t takenItem(Builders& builders) {
	std::deque<std::uint64_t>& from = builders.queue.empty() ? builders.prefetch : builders.queue;
	const std::uint64_t item        = from.front();
	from.pop_front();
	builders.busy += 1;
	return item;
}

void builtItem(Link& link, std::uint64_t item) {
	const std::uint32_t node = std::uint32_t(item) & nodeBits;
	const bool sharp         = (std::uint32_t(item) & sharpBit) != 0;
	const std::uint64_t left = item >> 32;
	if (!stillAsked(link, node, sharp)) {
		return;
	}
	const std::uint32_t opened = openedNode(*link.geometry, node, sharp);
	if (sharp && left > 0) {
		queuePrefetches(link, childrenInView(link, opened, left - 1));
	}
}

void finishedItem(Builders& builders, std::uint64_t item) {
	const std::lock_guard held(builders.lock);
	builders.busy -= 1;
	builders.queued.erase(std::uint32_t(item));
	if (buildersIdle(builders)) {
		builders.drained.notify_all();
	}
}

void buildLoop(Link& link) {
	Builders& builders = link.builders;
	while (true) {
		std::unique_lock held(builders.lock);
		builders.wake.wait(held, [&] {
			return itemWaits(builders);
		});
		if (builders.closing) {
			return;
		}
		const std::uint64_t item = takenItem(builders);
		held.unlock();
		builtItem(link, item);
		finishedItem(builders, item);
	}
}

void startBuilders(Link& link, int count) {
	for (int k = 0; k < std::max(1, count); ++k) {
		link.builders.threads.emplace_back(buildLoop, std::ref(link));
	}
}

void stopBuilders(Link& link) {
	Builders& builders = link.builders;
	{
		const std::lock_guard held(builders.lock);
		builders.closing = true;
		builders.queue.clear();
		builders.prefetch.clear();
	}
	builders.wake.notify_all();
	for (std::thread& thread : builders.threads) {
		thread.join();
	}
	builders.threads.clear();
}

std::uint64_t askItem(std::uint32_t asked) {
	return std::uint64_t(asked) | (aheadDepth << 32);
}

void queueAsks(Link& link, const AskedNodes& asked) {
	Builders& builders = link.builders;
	{
		const std::lock_guard held(builders.lock);
		std::deque<std::uint64_t> fresh;
		std::unordered_set<std::uint32_t> again;
		for (std::size_t k = 0; k < asked.nodes.size(); ++k) {
			const std::uint32_t node = asked.nodes[k];
			const bool sharp         = (node & sharpBit) != 0;
			const bool fresher       = builders.queued.insert(node).second;
			if (!fresher && k < asked.near && sharp && again.insert(node).second) {
				fresh.push_back(askItem(node));
			}
			if (fresher && !sharp) {
				builders.prefetch.push_back(node);
			}
			if (fresher && sharp) {
				fresh.push_back(askItem(node));
			}
		}
		std::erase_if(builders.queue, [&](std::uint64_t item) {
			return again.contains(std::uint32_t(item));
		});
		builders.queue.insert(builders.queue.begin(), fresh.begin(), fresh.end());
	}
	builders.wake.notify_all();
}

void waitForBuilds(Link& link) {
	Builders& builders = link.builders;
	std::unique_lock held(builders.lock);
	builders.drained.wait(held, [&] {
		return buildersIdle(builders);
	});
}

void droppedQueue(Link& link) {
	Builders& builders = link.builders;
	const std::lock_guard held(builders.lock);
	for (const std::uint64_t item : builders.queue) {
		builders.queued.erase(std::uint32_t(item));
	}
	for (const std::uint64_t item : builders.prefetch) {
		builders.queued.erase(std::uint32_t(item));
	}
	builders.queue.clear();
	builders.prefetch.clear();
}

}
