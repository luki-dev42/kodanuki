#include "viewer/scene_view.h"
#include "plugins/geometry/tree/lazy.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <utility>

namespace kodanuki::viewer {

using Clock = std::chrono::steady_clock;

static SceneShown shownOf(const SceneFile& file, const std::string& error) {
	return SceneShown {
		.camera    = file.shot.camera,
		.clip      = file.shot.clip,
		.timed     = file.timed,
		.sun       = sunOf(file.lighting),
		.lamps     = lampsOf(file.lighting),
		.grade     = file.shot.grade,
		.materials = std::uint32_t(file.looks.materials.size()),
		.error     = error,
	};
}

static void placedTile(SceneView& view, std::uint32_t tile) {
	Link& link                 = *view.link;
	const PlacedLeaves written = readPlacedTile(link.leaves, link.built->tree, tile);
	writeTileWords(view.buffers, link.leaves, written.leaves);
	for (const std::uint32_t slot : written.slots) {
		const IndexRange one = {
			.first = slot,
			.end   = std::size_t(slot) + 1,
		};
		writeSlotLast(view.buffers, link.leaves, one);
	}
}

static void setTileHook(SceneView& view) {
	Growth& growth = *view.link->built->tree.growth;
	const std::lock_guard held(growth.lock);
	growth.tilePlaced = [&view](std::uint32_t tile) {
		placedTile(view, tile);
	};
}

static void clearTileHook(SceneView& view) {
	Growth& growth = *view.link->built->tree.growth;
	const std::lock_guard held(growth.lock);
	growth.tilePlaced = {};
}

static VkExtent2D frameSize(const Link& link) {
	return { std::uint32_t(link.options.width), std::uint32_t(link.options.height) };
}

double millisecondsSince(Clock::time_point started) {
	return std::chrono::duration<double, std::milli>(Clock::now() - started).count();
}

static std::vector<std::uint32_t> openingLightWords(const SceneLooks& looks) {
	const Clock::time_point started        = Clock::now();
	const std::vector<std::uint32_t> words = compiledLightWords(looks.patterns);
	if (words.empty()) {
		std::fprintf(stderr, "kodanuki_view: glslc could not compile the light pass with the scene's patterns (is glslc on the PATH?); the patterns show flat colours\n");
		return std::vector<std::uint32_t>(flatLightWords().begin(), flatLightWords().end());
	}
	std::printf("link: the light pass compiled with the scene's patterns in %.0f ms\n", millisecondsSince(started));
	return words;
}

static PassBuffers passBuffersOf(const SceneView& view) {
	return PassBuffers {
		.tree  = view.buffers,
		.looks = view.looks,
	};
}

std::unique_ptr<SceneView> openedSceneView(const Device& device, const ViewerOptions& options) {
	std::unique_ptr<Link> link             = openedLink(options);
	const Tree& tree                       = link->built->tree;
	const TreeBuffers buffers              = createdTreeBuffers(device, tree, link->file.scene, link->leaves);
	const VkExtent2D size                  = frameSize(*link);
	const SceneShown shown                 = shownOf(link->file, "");
	const SceneLooks looks                 = sceneLooks(link->file, options.threads);
	const std::vector<std::uint32_t> words = openingLightWords(looks);
	const PassSetup setup                  = {
		.options    = options,
		.size       = size,
		.lightWords = words,
	};
	const ScenePasses passes = createdScenePasses(device, setup);
	std::unique_ptr<SceneView> view(new SceneView {
		.device      = device,
		.link        = std::move(link),
		.buffers     = buffers,
		.looks       = createdLookBuffers(device, looks),
		.patterns    = looks.patterns,
		.passes      = passes,
		.timing      = createdTiming(device, std::uint32_t(runningPassNames(passes).size())),
		.tops        = noTops(),
		.scene       = shown,
		.maintenance = freshMaintenance(treePlace(tree), options.headless && options.wait, options.time.value_or(0)),
		.history     = freshHistory(),
		.size        = size,
		.name        = std::filesystem::path(options.scene).stem().string(),
		.options     = options,
		.drawn       = 0,
	});
	bindPassBuffers(device, view->passes, passBuffersOf(*view));
	setTileHook(*view);
	return view;
}

void resizeSceneView(SceneView& view, VkExtent2D size) {
	if (size.width == 0 || size.height == 0 || (size.width == view.size.width && size.height == view.size.height)) {
		return;
	}
	vkDeviceWaitIdle(view.device.logical);
	const PassSetup setup = {
		.options    = view.options,
		.size       = size,
		.lightWords = {},
	};
	view.passes       = resizedPasses(view.device, view.passes, setup);
	view.size         = size;
	view.history      = freshHistory();
	view.link->aspect = double(size.width) / double(size.height);
}

void closeSceneView(SceneView& view) {
	finishMaintenance(view);
	clearTileHook(view);
	closeLink(*view.link);
	destroyTiming(view.device, view.timing);
	destroyScenePasses(view.device, view.passes);
	destroyLookBuffers(view.device, view.looks);
	destroyTreeBuffers(view.device, view.buffers);
}

static CameraBlock upscaledCamera(SceneView& view, const CameraBlock& camera) {
	if (!view.options.upscale) {
		return camera;
	}
	const UpscaledFrame upscaled = upscaledFrame(camera, view.history, view.size);
	view.history                 = upscaled.history;
	return upscaled.camera;
}

void recordScene(VkCommandBuffer commands, SceneView& view, const Camera& camera, FrameView shown) {
	view.drawn += 1;
	const FrameShown frameShown = {
		.view  = shown,
		.flags = frameFlags(view.options),
	};
	const PassFrame frame = {
		.passes  = view.passes,
		.buffers = view.buffers,
		.camera  = upscaledCamera(view, cameraBlock(camera, view.passes.drawnSize, frameShown)),
		.drawn   = view.drawn,
		.lamps   = std::uint32_t(view.scene.lamps.size()),
	};
	recordPasses(commands, frame, view.timing);
}

static void rebuiltScene(SceneView& view) {
	Link& link        = *view.link;
	const int threads = int(link.builders.threads.size());
	stopBuilders(link);
	rebuiltLink(link);
	startBuilders(link, threads);
	view.buffers = remappedTree(view.device, view.buffers, link.built->tree);
	setTileHook(view);
	std::printf("link: the tree could not follow the scene and was built anew\n");
}

static void writtenTops(SceneView& view, Tops tops) {
	view.tops = std::move(tops);
	writeTops(view.buffers, view.tops);
}

static std::string takenLooks(SceneView& view) {
	const SceneLooks looks = sceneLooks(view.link->file, view.options.threads);
	view.looks             = writtenLooks(view.device, view.looks, looks);
	if (looks.patterns == view.patterns) {
		return "";
	}
	const Clock::time_point started        = Clock::now();
	const std::vector<std::uint32_t> words = compiledLightWords(looks.patterns);
	if (words.empty()) {
		std::fprintf(stderr, "reload: glslc could not compile the scene's patterns; the light pass keeps the last ones\n");
		return "glslc could not compile the patterns";
	}
	view.passes   = withLightWords(view.device, view.passes, words);
	view.patterns = looks.patterns;
	std::printf("reload: the light pass compiled again with the scene's patterns in %.0f ms\n", millisecondsSince(started));
	return "";
}

static void writtenSceneLeaves(SceneView& view) {
	Link& link = *view.link;
	const std::lock_guard held(link.built->tree.growth->lock);
	link.leaves.ownSpace        = ownSpaceMaterials(link.file.looks);
	const TreeBuffers written   = withSceneLeaves(view.device, view.buffers, link.file.scene, link.leaves);
	view.buffers.sceneLeaves    = written.sceneLeaves;
	view.buffers.placements     = written.placements;
	view.buffers.sceneLeafCount = written.sceneLeafCount;
}

static void takenLoad(SceneView& view, const MaintenanceResult& result) {
	Link& link            = *view.link;
	const SceneLoad& load = result.load;
	if (!load.loaded) {
		std::fprintf(stderr, "reload: %s\n", load.error.c_str());
		view.scene.error = load.error;
		return;
	}
	view.history.still = 0;
	if (result.reloaded) {
		std::printf("reload: %s loaded again\n", view.name.c_str());
		view.history = freshHistory();
	}
	if (!load.kept) {
		rebuiltScene(view);
	}
	writtenSceneLeaves(view);
	const std::string error = takenLooks(view);
	bindPassBuffers(view.device, view.passes, passBuffersOf(view));
	view.scene = shownOf(link.file, error);
}

void takenScene(SceneView& view, const MaintenanceResult& result) {
	if (result.load.loaded || !result.load.error.empty()) {
		takenLoad(view, result);
	}
	if (!result.load.kept) {
		const Tree& tree = view.link->built->tree;
		const std::lock_guard held(tree.growth->lock);
		writtenTops(view, madeTops(tree, view.link->file.scene));
		return;
	}
	if (result.newTops) {
		writtenTops(view, result.tops);
	}
}

double medianOf(std::vector<double> values) {
	if (values.empty()) {
		return 0;
	}
	std::sort(values.begin(), values.end());
	return values[values.size() / 2];
}

double sumOf(const std::vector<double>& values) {
	double sum = 0;
	for (const double value : values) {
		sum += value;
	}
	return sum;
}

static double mostOf(const std::vector<double>& values) {
	return values.empty() ? 0 : *std::max_element(values.begin(), values.end());
}

void printTreeSummary(const SceneView& view) {
	const Maintenance& maintenance = view.maintenance;
	std::printf("maintenance: %zu, p50 %.2f ms, max %.2f ms; loads of the scene: %zu, p50 %.2f ms, max %.2f ms\n", maintenance.milliseconds.size(), medianOf(maintenance.milliseconds), mostOf(maintenance.milliseconds), maintenance.loadMilliseconds.size(), medianOf(maintenance.loadMilliseconds), mostOf(maintenance.loadMilliseconds));
	const Tree& tree     = view.link->built->tree;
	const Growth& growth = *tree.growth;
	std::printf("tree: opened %llu, reset %llu, forgotten %llu, nodes %zu, held %.0f MB, tiles run %llu (%.1f s), held %zu\n", (unsigned long long)growth.opened, (unsigned long long)growth.reset, (unsigned long long)growth.forgotten, tree.nodes.size(), double(heldBytes(tree)) / 1048576.0, (unsigned long long)growth.tiles.evaluated, growth.tiles.seconds, growth.tiles.numbers.size());
}

}
