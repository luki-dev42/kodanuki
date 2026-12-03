#include "viewer/link.h"
#include "plugins/geometry/tree/build.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/walk.h"
#include "sdf/compare.h"
#include "syntax/evaluator.h"

#include <cstdio>
#include <limits>
#include <utility>

namespace kodanuki::viewer {

constexpr int mostForwardWaits = 240;

std::vector<std::string> optionWords(const ViewerOptions& options) {
	std::vector<std::string> words = { "kodanuki_view", options.scene, "--threads", std::to_string(options.threads) };
	if (options.width > 0) {
		words.insert(words.end(), { "--size", std::to_string(options.width), std::to_string(options.height) });
	}
	if (options.memory > 0) {
		words.insert(words.end(), { "--memory", std::to_string(options.memory) });
	}
	return words;
}

Options linkOptions(SceneFile& file, const CommandLine& arguments, const ViewerOptions& options) {
	Options read            = readOptions(file, arguments);
	read.choices.keepStale  = !options.wait;
	read.choices.keepPages  = true;
	read.choices.paintWords = true;
	read.choices.reserve    = options.reserve;
	read.choices.forgiving  = true;
	return read;
}

void builtLink(Link& link, const Choices& choices) {
	link.built.reset();
	link.geometry.reset();
	link.built.emplace(builtGeometry(link.file, choices, choices.forgiving));
	link.geometry.emplace(treeGeometry(link.file.scene, link.built->tree));
}

std::unique_ptr<Link> openedLink(const ViewerOptions& options) {
	const double time = options.time.value_or(0);
	std::unique_ptr<Link> link(new Link {
		.path         = options.scene,
		.words        = optionWords(options),
		.values       = {},
		.options      = {},
		.file         = sceneAtOrExit(options.scene, time),
		.time         = time,
		.built        = std::nullopt,
		.geometry     = std::nullopt,
		.aspect       = 1,
		.viewed       = {},
		.viewLock     = {},
		.builders     = idleBuilders(),
		.drawing      = {},
		.forwardWaits = {},
		.leaves       = emptyLeaves(),
	});
	link->values                = wordValues(link->words);
	const CommandLine arguments = {
		.count  = int(link->values.size()),
		.values = link->values.data(),
	};
	link->options = linkOptions(link->file, arguments, options);
	link->file    = reloadedFile(std::move(link->file), link->options);
	link->aspect  = double(link->options.width) / double(link->options.height);
	link->viewed  = link->file.shot.camera;
	builtLink(*link, link->options.choices);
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

Shot viewShot(const Link& link, const Camera& view) {
	Shot shot          = link.file.shot;
	shot.camera.eye    = view.eye;
	shot.camera.target = view.target;
	shot.camera.up     = view.up;
	shot.camera.fov    = view.fov;
	shot.render.far    = std::numeric_limits<float>::infinity();
	return shot;
}

bool standsBuilt(const Tree& tree, std::uint32_t node) {
	return node < tree.nodes.size() && nodeBuilt(tree, node);
}

std::uint32_t branchAt(const Tree& tree, std::uint32_t node, int slot) {
	if (node >= tree.nodes.size() || slotKind(tree.nodes[node], slot) != CellKind::Branch) {
		return noNode;
	}
	return slotPayload(tree.nodes[node], slot);
}

bool forwardCovers(Link& link, std::uint32_t loose, std::uint32_t finer, std::vector<std::uint64_t>& wanted) {
	const Tree& tree = link.built->tree;
	if (finer >= tree.nodes.size() || !standsBuilt(tree, finer)) {
		return true;
	}
	bool covered = true;
	for (int slot = 0; slot < 64; ++slot) {
		const std::uint32_t child = branchAt(tree, finer, slot);
		if (child >= tree.nodes.size() || !boxInView(link, nodeBox(tree, child))) {
			continue;
		}
		if (!standsBuilt(tree, child)) {
			wanted.push_back(std::uint64_t(child) | 0x80000000ull | (std::uint64_t(1) << 32));
			covered = false;
			continue;
		}
		const std::uint32_t below = branchAt(tree, loose, slot);
		if (below < tree.nodes.size() && standsBuilt(tree, below) && !forwardCovers(link, below, child, wanted)) {
			covered = false;
		}
	}
	return covered;
}

std::vector<std::uint32_t> heldForwards(Link& link, std::vector<std::uint64_t>& wanted) {
	Growth& growth = *link.built->tree.growth;
	std::vector<std::uint32_t> ready;
	std::vector<std::uint32_t> waiting;
	for (const std::uint32_t loose : std::exchange(growth.forwarded, {})) {
		const std::uint32_t finer = loose < growth.records.size() ? growth.records[loose].forward : noNode;
		int& waited               = link.forwardWaits[loose];
		std::vector<std::uint64_t> missing;
		const bool covered = finer == noNode || forwardCovers(link, loose, finer, missing);
		if (covered || ++waited > mostForwardWaits) {
			ready.push_back(loose);
			link.forwardWaits.erase(loose);
			continue;
		}
		waiting.push_back(loose);
		wanted.insert(wanted.end(), missing.begin(), missing.end());
	}
	growth.forwarded = ready;
	return waiting;
}

void foldedForwards(Link& link) {
	Tree& tree = link.built->tree;
	for (const std::uint32_t loose : std::exchange(tree.growth->forwarded, {})) {
		const std::lock_guard held(link.drawing);
		collapseForward(tree, loose);
	}
}

void preparedLink(Link& link, const Camera& view, bool moved) {
	Tree& tree      = link.built->tree;
	const Shot shot = viewShot(link, view);
	setViewed(link, view);
	std::vector<std::uint64_t> wanted;
	const std::vector<std::uint32_t> waiting = heldForwards(link, wanted);
	foldedForwards(link);
	moveReach(tree, shotReach(shot));
	prepareTree(tree, shot, moved);
	tree.growth->forwarded.insert(tree.growth->forwarded.end(), waiting.begin(), waiting.end());
	std::erase_if(wanted, [&](std::uint64_t item) {
		return !stillAsked(link, std::uint32_t(item) & 0x7FFFFFFFu, true);
	});
	queuePrefetches(link, wanted);
}

void grownToScene(Link& link) {
	Tree& tree = link.built->tree;
	if (link.options.choices.framed) {
		return;
	}
	growRegion(tree, reachedHull(heldBoxes(tree.growth->boxes.boxes, link.file.scene), link.file.shot));
}

bool takenFile(Link& link, SceneFile next) {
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
	Choices again = link.options.choices;
	again.least   = link.built->tree.growth->detail.least;
	builtLink(link, again);
	link.forwardWaits.clear();
	link.leaves = emptyLeaves();
}

std::vector<std::uint32_t> sceneLeafMaterials(const Scene& scene) {
	std::vector<std::uint32_t> materials;
	for (const Leaf& leaf : scene.leaves) {
		materials.push_back(leaf.material);
	}
	return materials;
}

}
