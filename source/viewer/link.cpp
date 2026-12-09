#include "viewer/link.h"
#include "plugins/geometry/tree/build.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/walk.h"
#include "sdf/compare.h"
#include "shared/parallel.h"
#include "syntax/evaluator.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <limits>
#include <utility>

namespace kodanuki::viewer {

static std::vector<std::string> optionWords(const ViewerOptions& options) {
	std::vector<std::string> words = { "kodanuki_view", options.scene, "--threads", std::to_string(options.threads) };
	if (options.width > 0) {
		words.insert(words.end(), { "--size", std::to_string(options.width), std::to_string(options.height) });
	}
	if (options.memory > 0) {
		words.insert(words.end(), { "--memory", std::to_string(options.memory) });
	}
	return words;
}

static Options linkOptions(SceneFile& file, const CommandLine& arguments, const ViewerOptions& options) {
	Options read            = readOptions(file, arguments);
	read.choices.keepStale  = !options.wait;
	read.choices.keepPages  = true;
	read.choices.paintWords = true;
	read.choices.reserve    = options.reserve;
	read.choices.forgiving  = true;
	return read;
}

static void builtLink(Link& link, const Choices& choices) {
	link.built.reset();
	link.geometry.reset();
	link.built.emplace(builtGeometry(link.file, choices, choices.forgiving));
	link.geometry.emplace(treeGeometry(link.file.scene, link.built->tree));
}

std::unique_ptr<Link> openedLink(const ViewerOptions& options) {
	const double time = options.time.value_or(0);
	std::unique_ptr<Link> link(new Link {
		.path     = options.scene,
		.words    = optionWords(options),
		.values   = {},
		.options  = {},
		.file     = sceneAtOrExit(options.scene, time),
		.time     = time,
		.built    = std::nullopt,
		.geometry = std::nullopt,
		.aspect   = 1,
		.viewed   = {},
		.viewLock = {},
		.builders = idleBuilders(),
		.aside    = {},
		.leaves   = {},
	});
	link->values                = wordValues(link->words);
	const CommandLine arguments = {
		.count  = int(link->values.size()),
		.values = link->values.data(),
	};
	link->options = linkOptions(link->file, arguments, options);
	link->file    = reloadedFile(std::move(link->file), link->options);
	link->leaves  = emptyLeaves(link->file.scene, link->file.looks);
	link->aspect  = double(link->options.width) / double(link->options.height);
	link->viewed  = link->file.shot.camera;
	builtLink(*link, link->options.choices);
	link->built->tree.growth->workers = options.threads + options.builders;
	startBuilders(*link, options.builders);
	return link;
}

void closeLink(Link& link) {
	stopBuilders(link);
}

void setViewed(Link& link, const Camera& view) {
	const std::lock_guard held(link.viewLock);
	link.viewed = view;
}

Camera viewedOf(Link& link) {
	const std::lock_guard held(link.viewLock);
	return link.viewed;
}

static Shot viewShot(const Link& link, const Camera& view) {
	Shot shot          = link.file.shot;
	shot.camera.eye    = view.eye;
	shot.camera.target = view.target;
	shot.camera.up     = view.up;
	shot.camera.fov    = view.fov;
	shot.render.far    = std::numeric_limits<float>::infinity();
	return shot;
}

static bool standsBuilt(const Tree& tree, std::uint32_t node) {
	return node < tree.nodes.size() && nodeBuilt(tree, node);
}

static std::uint32_t branchAt(const Tree& tree, std::uint32_t node, int slot) {
	if (node >= tree.nodes.size() || slotKind(tree.nodes[node], slot) != CellKind::Branch) {
		return noNode;
	}
	return slotPayload(tree.nodes[node], slot);
}

static bool closureBuilt(Tree& tree, const ViewPyramid& view, std::uint32_t node, std::vector<std::uint32_t>& missing) {
	std::atomic_ref<std::uint8_t>(tree.nodes[node].stamp).store(tree.frame, std::memory_order_relaxed);
	bool built = true;
	for (int slot = 0; slot < 64; ++slot) {
		const std::uint32_t child = branchAt(tree, node, slot);
		if (child >= tree.nodes.size() || !boxInPyramid(view, nodeBox(tree, child))) {
			continue;
		}
		if (!standsBuilt(tree, child)) {
			missing.push_back(child);
			built = false;
			continue;
		}
		built = closureBuilt(tree, view, child, missing) && built;
	}
	return built;
}

static bool heldAside(Tree& tree, const ViewPyramid& view, std::uint32_t loose, std::vector<std::uint32_t>& missing) {
	const std::uint32_t finer = loose < tree.growth->records.size() ? tree.growth->records[loose].forward : noNode;
	if (finer == noNode || !standsBuilt(tree, finer)) {
		return false;
	}
	std::atomic_ref<std::uint8_t>(tree.nodes[loose].stamp).store(tree.frame, std::memory_order_relaxed);
	return !closureBuilt(tree, view, finer, missing);
}

void asideForwards(Link& link) {
	Tree& tree = link.built->tree;
	link.aside = std::exchange(tree.growth->forwarded, {});
	for (const std::uint32_t loose : link.aside) {
		if (loose < tree.nodes.size()) {
			std::atomic_ref<std::uint8_t>(tree.nodes[loose].stamp).store(tree.frame, std::memory_order_relaxed);
		}
	}
}

void preparedLink(Link& link, const Camera& view, bool moved) {
	Tree& tree      = link.built->tree;
	const Shot shot = viewShot(link, view);
	setViewed(link, view);
	moveReach(tree, shotReach(shot));
	prepareTree(tree, shot, moved);
	tree.growth->forwarded.insert(tree.growth->forwarded.end(), link.aside.begin(), link.aside.end());
	link.aside.clear();
}

std::vector<std::uint8_t> nodeStates(const Link& link) {
	const Tree& tree = link.built->tree;
	std::vector<std::uint8_t> states(tree.nodes.size());
	for (std::uint32_t node = 0; node < states.size(); ++node) {
		states[node] = tree.nodes[node].state;
	}
	return states;
}

std::vector<std::uint32_t> loosenedSince(const Link& link, const std::vector<std::uint8_t>& before) {
	const Tree& tree = link.built->tree;
	std::vector<std::uint32_t> loosened;
	for (std::uint32_t node = 0; node < before.size() && node < tree.nodes.size(); ++node) {
		const bool stood = NodeState(before[node]) == NodeState::Fine || NodeState(before[node]) == NodeState::Forwarded;
		if (stood && NodeState(tree.nodes[node].state) == NodeState::Loose) {
			loosened.push_back(node);
		}
	}
	return loosened;
}

static std::vector<std::uint32_t> touchedInView(Link& link, const std::vector<std::uint32_t>& touched) {
	const Tree& tree       = link.built->tree;
	const ViewPyramid view = viewPyramid(link);
	std::vector<std::uint32_t> found;
	for (const std::uint32_t node : touched) {
		if (NodeState(tree.nodes[node].state) == NodeState::Loose && nodeShown(tree, node) && boxInPyramid(view, nodeBox(tree, node))) {
			found.push_back(node);
		}
	}
	return found;
}

void builtTouched(Link& link, const std::vector<std::uint32_t>& touched) {
	Tree& tree                            = link.built->tree;
	const ViewPyramid view                = viewPyramid(link);
	const std::vector<std::uint32_t> seen = touchedInView(link, touched);
	std::vector<std::uint32_t> round      = seen;
	while (!round.empty()) {
		inParallel(std::min(tree.growth->workers, int(round.size())), round.size(), [&](std::size_t k) {
			openedNode(*link.geometry, round[k], true);
		});
		round.clear();
		for (const std::uint32_t loose : seen) {
			heldAside(tree, view, loose, round);
		}
	}
}

std::vector<std::uint32_t> readyForwards(Link& link) {
	Tree& tree             = link.built->tree;
	const ViewPyramid view = viewPyramid(link);
	std::vector<std::uint32_t> ready;
	std::vector<std::uint32_t> held;
	std::vector<std::uint32_t> missing;
	for (const std::uint32_t loose : std::exchange(tree.growth->forwarded, {})) {
		(heldAside(tree, view, loose, missing) ? held : ready).push_back(loose);
	}
	tree.growth->forwarded = std::move(held);
	queueChased(link, missing);
	return ready;
}

void foldForwards(Link& link, const std::vector<std::uint32_t>& ready) {
	for (const std::uint32_t loose : ready) {
		collapseForward(link.built->tree, loose);
	}
}

static void grownToScene(Link& link) {
	Tree& tree = link.built->tree;
	if (link.options.choices.framed) {
		return;
	}
	growRegion(tree, reachedHull(heldBoxes(tree.growth->boxes.boxes, link.file.scene), link.file.shot));
}

static bool takenFile(Link& link, SceneFile next) {
	SceneFile& file   = link.file;
	const bool shapes = !sameShapes(file.scene, next.scene);
	carriedTiles(file.scene, next.scene);
	if (shapes) {
		file.scene = std::move(next.scene);
	}
	if (!shapes) {
		file.scene.tiles = std::move(next.scene.tiles);
	}
	file.looks    = std::move(next.looks);
	file.lighting = std::move(next.lighting);
	file.shot     = std::move(next.shot);
	file.timed    = next.timed;
	return shapes;
}

SceneLoad loadedAgain(Link& link, double time) {
	LoadedScene loaded = loadScene(link.path, time);
	if (!loaded.error.empty()) {
		return SceneLoad {
			.loaded = false,
			.error  = loaded.error,
			.kept   = true,
		};
	}
	const bool shapes = takenFile(link, reloadedFile(std::move(loaded.file), link.options));
	link.time         = time;
	const bool kept   = !shapes || keptGeometry(*link.built, link.file, viewedOf(link).eye);
	if (shapes && kept) {
		grownToScene(link);
		link.geometry.reset();
		link.geometry.emplace(treeGeometry(link.file.scene, link.built->tree));
	}
	return SceneLoad {
		.loaded = true,
		.error  = "",
		.kept   = kept,
	};
}

void rebuiltLink(Link& link) {
	Choices again     = link.options.choices;
	again.least       = link.built->tree.growth->detail.least;
	const int workers = link.built->tree.growth->workers;
	builtLink(link, again);
	link.built->tree.growth->workers = workers;
	link.aside.clear();
	link.leaves = emptyLeaves(link.file.scene, link.file.looks);
}

}
