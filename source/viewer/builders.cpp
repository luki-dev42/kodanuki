#include "viewer/builders.h"
#include "math/vector.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/tree.h"
#include "viewer/link.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <unordered_set>

namespace kodanuki::viewer {

constexpr std::uint32_t sharpBit   = 0x80000000u;
constexpr std::uint32_t nodeBits   = 0x7FFFFFFFu;
constexpr std::uint64_t aheadDepth = 2;
constexpr double viewMargin        = 1.1;
constexpr int shadowTurn           = 3;

Builders idleBuilders() {
	return Builders {
		.lock          = {},
		.wake          = {},
		.drained       = {},
		.queue         = {},
		.chased        = {},
		.shadowed      = {},
		.passedShadows = 0,
		.prefetch      = {},
		.queued        = {},
		.busy          = 0,
		.paused        = false,
		.closing       = false,
		.threads       = {},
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

ViewPyramid viewPyramid(Link& link) {
	const Camera view          = viewedOf(link);
	const math::Vector forward = math::normalized(view.target - view.eye);
	const math::Vector right   = math::normalized(math::cross(forward, view.up));
	const math::Vector up      = math::cross(right, forward);
	const double tallest       = std::tan(double(view.fov) / 2) * viewMargin;
	const double widest        = tallest * link.aspect;
	return ViewPyramid {
		.eye   = view.eye,
		.sides = { forward, forward * widest - right, forward * widest + right, forward * tallest - up, forward * tallest + up },
	};
}

bool boxInPyramid(const ViewPyramid& view, const Box& box) {
	return std::ranges::all_of(view.sides, [&](const math::Vector& side) {
		return farthestAlong(side, box, view.eye) >= 0;
	});
}

std::vector<std::uint32_t> unbuiltInView(Link& link, std::uint32_t opened) {
	const Tree& tree = linkedTree(link);
	std::vector<std::uint32_t> found;
	if (opened >= tree.nodes.size() || !builtState(nodeStateOf(tree, opened))) {
		return found;
	}
	const ViewPyramid view = viewPyramid(link);
	const PackedNode& node = tree.nodes[opened];
	for (int slot = 0; slot < 64; ++slot) {
		const std::uint32_t child = slotKind(node, slot) == CellKind::Branch ? slotPayload(node, slot) : noNode;
		if (child >= tree.nodes.size() || NodeState(nodeStateOf(tree, child)) != NodeState::Unbuilt || !boxInPyramid(view, nodeBox(tree, child))) {
			continue;
		}
		found.push_back(child);
	}
	return found;
}

std::vector<std::uint64_t> childrenInView(Link& link, std::uint32_t opened, std::uint64_t ahead) {
	std::vector<std::uint64_t> found;
	for (const std::uint32_t child : unbuiltInView(link, opened)) {
		found.push_back(std::uint64_t(child) | sharpBit | (ahead << 32));
	}
	return found;
}

double boxDistance(const Box& box, const math::Vector& point) {
	const double x = std::max({ box.axes[0].lower - point.x, 0.0, point.x - box.axes[0].upper });
	const double y = std::max({ box.axes[1].lower - point.y, 0.0, point.y - box.axes[1].upper });
	const double z = std::max({ box.axes[2].lower - point.z, 0.0, point.z - box.axes[2].upper });
	return std::sqrt(x * x + y * y + z * z);
}

void queueChased(Link& link, const std::vector<std::uint32_t>& nodes) {
	if (nodes.empty()) {
		return;
	}
	const Tree& tree       = linkedTree(link);
	const math::Vector eye = viewedOf(link).eye;
	std::vector<double> distances;
	for (const std::uint32_t node : nodes) {
		distances.push_back(boxDistance(nodeBox(tree, node), eye));
	}
	Builders& builders = link.builders;
	{
		const std::lock_guard held(builders.lock);
		for (std::size_t k = 0; k < nodes.size(); ++k) {
			if (builders.queued.try_emplace(nodes[k] | sharpBit, Waiting::Chased).second) {
				builders.chased.emplace(distances[k], std::uint64_t(nodes[k]) | sharpBit);
			}
		}
	}
	builders.wake.notify_all();
}

void queuePrefetches(Link& link, const std::vector<std::uint64_t>& items) {
	if (items.empty()) {
		return;
	}
	Builders& builders = link.builders;
	{
		const std::lock_guard held(builders.lock);
		for (const std::uint64_t item : items) {
			if (builders.queued.try_emplace(std::uint32_t(item), Waiting::Prefetched).second) {
				builders.prefetch.push_back(item);
			}
		}
	}
	builders.wake.notify_all();
}

bool nothingQueued(const Builders& builders) {
	return builders.queue.empty() && builders.chased.empty() && builders.shadowed.empty() && builders.prefetch.empty();
}

bool buildersIdle(const Builders& builders) {
	return builders.busy == 0 && nothingQueued(builders);
}

bool itemWaits(const Builders& builders) {
	return builders.closing || (!builders.paused && !nothingQueued(builders));
}

std::uint64_t frontTaken(std::deque<std::uint64_t>& from) {
	const std::uint64_t item = from.front();
	from.pop_front();
	return item;
}

std::uint64_t takenItem(Builders& builders) {
	builders.busy += 1;
	const bool shadowWaits = !builders.shadowed.empty();
	const bool shadowDue   = shadowWaits && (builders.passedShadows >= shadowTurn || (builders.queue.empty() && builders.chased.empty()));
	builders.passedShadows = shadowWaits && !shadowDue ? builders.passedShadows + 1 : 0;
	if (shadowDue) {
		return frontTaken(builders.shadowed);
	}
	if (!builders.queue.empty()) {
		return frontTaken(builders.queue);
	}
	if (!builders.chased.empty()) {
		const std::uint64_t item = builders.chased.begin()->second;
		builders.chased.erase(builders.chased.begin());
		return item;
	}
	return frontTaken(builders.prefetch);
}

void builtItem(Link& link, std::uint64_t item) {
	const std::uint32_t node = std::uint32_t(item) & nodeBits;
	const bool sharp         = (std::uint32_t(item) & sharpBit) != 0;
	const std::uint64_t left = item >> 32;
	if (!stillAsked(link, node, sharp)) {
		return;
	}
	const std::uint32_t opened = openedNode(*link.geometry, node, sharp);
	if (!nodeShown(linkedTree(link), opened)) {
		queueChased(link, unbuiltInView(link, opened));
		return;
	}
	if (sharp && left > 0) {
		queuePrefetches(link, childrenInView(link, opened, left - 1));
	}
}

void finishedItem(Builders& builders, std::uint64_t item) {
	const std::lock_guard held(builders.lock);
	builders.busy -= 1;
	builders.queued.erase(std::uint32_t(item));
	if (builders.busy == 0) {
		builders.drained.notify_all();
	}
}

void buildLoop(Link& link) {
	Builders& builders = link.builders;
	while (true) {
		std::unique_lock held(builders.lock);
		link.built->tree.growth->idle.fetch_add(1);
		builders.wake.wait(held, [&] {
			return itemWaits(builders);
		});
		link.built->tree.growth->idle.fetch_sub(1);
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
	link.builders.closing = false;
	link.builders.paused  = false;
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
		builders.chased.clear();
		builders.shadowed.clear();
		builders.prefetch.clear();
		builders.queued.clear();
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
			const std::uint32_t node   = asked.nodes[k];
			const bool sharp           = (node & sharpBit) != 0;
			const Waiting waits        = sharp ? Waiting::Asked : Waiting::Shadowed;
			const auto [entry, placed] = builders.queued.try_emplace(node, waits);
			const bool fresher         = placed || waits < entry->second;
			entry->second              = fresher ? waits : entry->second;
			if (!fresher && k < asked.near && sharp && again.insert(node).second) {
				fresh.push_back(askItem(node));
			}
			if (fresher && !sharp) {
				builders.shadowed.push_back(node);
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
	for (const std::uint64_t item : builders.shadowed) {
		builders.queued.erase(std::uint32_t(item));
	}
	for (const std::uint64_t item : builders.prefetch) {
		builders.queued.erase(std::uint32_t(item));
	}
	for (const auto& [distance, item] : builders.chased) {
		builders.queued.erase(std::uint32_t(item));
	}
	builders.queue.clear();
	builders.chased.clear();
	builders.shadowed.clear();
	builders.prefetch.clear();
}

void pauseBuilders(Link& link) {
	const std::lock_guard held(link.builders.lock);
	link.builders.paused = true;
}

void waitForBuilding(Link& link) {
	Builders& builders = link.builders;
	std::unique_lock held(builders.lock);
	builders.drained.wait(held, [&] {
		return builders.busy == 0;
	});
}

void resumeBuilders(Link& link) {
	{
		const std::lock_guard held(link.builders.lock);
		link.builders.paused = false;
	}
	link.builders.wake.notify_all();
}

}
