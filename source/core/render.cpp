#include "core/render.h"

#include "core/camera.h"
#include "core/frame.h"
#include "sdf/compare.h"
#include "syntax/evaluator.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

static std::vector<Plugin> pluginsAt(const std::vector<std::string>& names, Point point) {
	std::vector<Plugin> plugins;
	for (const std::string& name : names) {
		const Plugin plugin = pluginNamed(name);
		if (plugin.point != point) {
			std::fprintf(stderr, "kodanuki: %s is not a plugin of the point it is named for\n", name.c_str());
			std::exit(1);
		}
		plugins.push_back(plugin);
	}
	return plugins;
}

static std::vector<Plugin> builtPlugins(const std::vector<std::string>& names) {
	std::vector<Plugin> plugins;
	for (const std::string& name : names) {
		if (pluginBuilt(name)) {
			plugins.push_back(pluginNamed(name));
		}
	}
	return plugins;
}

static Render drawnRender(const Renderer& renderer) {
	Render render = renderer.file.shot.render;
	render.width  = renderer.options.width;
	render.height = renderer.options.height;
	return render;
}

static FrameStep openingStep(const SceneFile& file, const Options& options) {
	Render render   = file.shot.render;
	render.width    = options.width;
	render.height   = options.height;
	const Lens lens = lensOf(file.shot.camera, render);

	const StepQuery query = {
		.lens   = lens,
		.change = Change::None,
	};

	return firstStep(query);
}

static std::vector<const std::vector<Plugin>*> loopPlugins(const Renderer& renderer) {
	return { &renderer.observers, &renderer.sinks, &renderer.sources };
}

static void watchedBy(const Renderer& renderer, const Plugin& plugin, Observing& observing) {
	void* state = stateOf(renderer, plugin.name);
	if (plugin.hooks.observed) {
		observing.frames.push_back(Watcher { .observed = plugin.hooks.observed, .state = state });
	}
	if (plugin.hooks.tallied) {
		observing.workers.push_back(Watcher { .observed = plugin.hooks.tallied, .state = state });
	}
}

static void refusedNeeds(const std::vector<std::string>& chosen, const Plugin& plugin) {
	for (const std::string& name : plugin.hooks.needed()) {
		if (std::find(chosen.begin(), chosen.end(), name) == chosen.end()) {
			std::fprintf(stderr, "kodanuki: %s needs %s, which this run does not choose\n", plugin.name.c_str(), name.c_str());
			std::exit(1);
		}
	}
}

static void checkedNeeds(const Options& options) {
	const std::vector<std::string> chosen = chosenPlugins(options);
	for (const std::string& name : chosen) {
		if (pluginBuilt(name) && pluginNamed(name).hooks.needed) {
			refusedNeeds(chosen, pluginNamed(name));
		}
	}
}

static int openRenderer(Renderer& renderer) {
	for (const std::vector<Plugin>* plugins : loopPlugins(renderer)) {
		for (const Plugin& plugin : *plugins) {
			if (plugin.hooks.openRenderer) {
				plugin.hooks.openRenderer(renderer);
			}
		}
	}
	for (const std::vector<Plugin>* plugins : loopPlugins(renderer)) {
		for (const Plugin& plugin : *plugins) {
			watchedBy(renderer, plugin, renderer.observing);
		}
	}
	return 0;
}

static bool nextSource(Renderer& renderer, const Plugin& source) {
	const std::uint32_t plugin = pluginIndex(source.name);
	const double begun         = frameStepBegun(renderer.observing, LoopStep::NextFrame, plugin, 0);
	const bool next            = source.hooks.nextFrame(renderer);
	frameStepEnded(renderer.observing, LoopStep::NextFrame, plugin, 0, begun);
	return next;
}

static Change sceneChange(const SceneFile& before, const SceneFile& next) {
	const Change lights = sameLighting(before.lighting, next.lighting) ? Change::None : Change::Lights;
	const Change looks  = sameLooks(before.looks, next.looks) ? Change::None : Change::Looks;
	const Change shapes = sameShapes(before.scene, next.scene) ? Change::None : Change::Shapes;
	return joinedChange(lights, joinedChange(looks, shapes));
}

static void sceneTaken(Renderer& renderer, SceneFile next) {
	SceneFile& file       = renderer.file;
	const Change change   = sceneChange(file, next);
	renderer.frame.change = joinedChange(renderer.frame.change, change);
	carriedTiles(file.scene, next.scene);
	if (changedBy(change, Change::Shapes)) {
		file.scene = std::move(next.scene);
	}
	if (!changedBy(change, Change::Shapes)) {
		file.scene.tiles = std::move(next.scene.tiles);
	}
	file.looks    = std::move(next.looks);
	file.lighting = std::move(next.lighting);
	file.shot     = std::move(next.shot);
	file.timed    = next.timed;
}

[[noreturn]] static void refusedScene(const std::string& message) {
	std::fprintf(stderr, "%s\n", message.c_str());
	std::exit(1);
}

static SceneFile sceneEvaluated(const Renderer& renderer, double time) {
	const std::string& path = renderer.path;
	LoadedScene loaded      = loadScene(path, time);
	if (!loaded.error.empty()) {
		refusedScene(loaded.error);
	}
	SceneFile next          = reloadedFile(std::move(loaded.file), renderer.options);
	next.shot.render.width  = renderer.file.shot.render.width;
	next.shot.render.height = renderer.file.shot.render.height;
	if (!sameSettings(renderer.file.shot, next.shot)) {
		refusedScene(path + ": render and clip must come out the same at every time; at time " + std::to_string(time) + " they differ");
	}
	return next;
}

void sceneAt(Renderer& renderer, double time) {
	if (time == renderer.frame.time) {
		return;
	}
	renderer.frame.time = time;
	if (!renderer.file.timed) {
		return;
	}
	const double begun = frameStepBegun(renderer.observing, LoopStep::Evaluate, corePlugin, 0);
	sceneTaken(renderer, sceneEvaluated(renderer, time));
	frameStepEnded(renderer.observing, LoopStep::Evaluate, corePlugin, 0, begun);
}

static bool nextFrame(Renderer& renderer) {
	renderer.frame.change = Change::None;
	for (const Plugin& source : renderer.sources) {
		if (!nextSource(renderer, source)) {
			return false;
		}
	}
	return true;
}

static World builtWorld(Renderer& renderer) {
	renderer.transport.hooks.openWorld(renderer);
	return World {
		.geometry = renderer.geometry.hooks.buildWorld(renderer),
	};
}

static bool rebuildsWorld(const Renderer& renderer) {
	return !renderer.world || changedBy(renderer.frame.change, joinedChange(Change::Cut, Change::Shapes));
}

static void restartedHistory(Renderer& renderer) {
	if (!renderer.world || changedBy(renderer.frame.change, Change::Cut)) {
		renderer.history         = emptyHistory();
		renderer.frame.restarted = true;
	}
}

static void buildWorld(Renderer& renderer) {
	if (!rebuildsWorld(renderer)) {
		if (changedBy(renderer.frame.change, joinedChange(Change::Lights, Change::Looks))) {
			renderer.transport.hooks.openWorld(renderer);
		}
		return;
	}
	const std::uint32_t plugin = pluginIndex(renderer.geometry.name);
	const double begun         = frameStepBegun(renderer.observing, LoopStep::BuildWorld, plugin, 0);
	restartedHistory(renderer);
	renderer.world.reset();
	renderer.world.emplace(builtWorld(renderer));
	frameStepEnded(renderer.observing, LoopStep::BuildWorld, plugin, 0, begun);
}

static void prepareFrame(Renderer& renderer) {
	const double begun   = frameStepBegun(renderer.observing, LoopStep::PrepareFrame, corePlugin, 0);
	const Lens lens      = lensOf(renderer.frame.camera, drawnRender(renderer));
	const bool restarted = renderer.frame.restarted;

	const StepQuery query = {
		.lens   = lens,
		.change = renderer.frame.change,
	};

	renderer.step            = restarted ? firstStep(query) : nextStep(renderer.step, query);
	renderer.frame.restarted = false;
	frameStepEnded(renderer.observing, LoopStep::PrepareFrame, corePlugin, 0, begun);
}

static void drawFrame(Renderer& renderer) {
	const std::uint32_t tiles = frameTiles(renderer);
	const double begun        = frameStepBegun(renderer.observing, LoopStep::DrawFrame, corePlugin, tiles);
	drawnFrame(renderer);
	frameStepEnded(renderer.observing, LoopStep::DrawFrame, corePlugin, tiles, begun);
}

static void deliveredTo(Renderer& renderer, const Plugin& plugin, const Image& shown) {
	const std::uint32_t index = pluginIndex(plugin.name);
	const double begun        = frameStepBegun(renderer.observing, LoopStep::DeliverFrame, index, 0);
	plugin.hooks.deliverFrame(renderer, shown);
	frameStepEnded(renderer.observing, LoopStep::DeliverFrame, index, 0, begun);
}

static void deliverFrame(Renderer& renderer) {
	const Image shown = std::move(renderer.drawn.image);
	for (const std::vector<Plugin>* plugins : { &renderer.sinks, &renderer.observers }) {
		for (const Plugin& plugin : *plugins) {
			if (plugin.hooks.deliverFrame) {
				deliveredTo(renderer, plugin, shown);
			}
		}
	}
	renderer.frame.index += 1;
}

static int closeRenderer(Renderer& renderer) {
	renderer.world.reset();
	for (const std::vector<Plugin>* plugins : loopPlugins(renderer)) {
		for (const Plugin& plugin : *plugins) {
			if (plugin.hooks.closeRenderer) {
				plugin.hooks.closeRenderer(renderer);
			}
		}
	}
	return 0;
}

const Renderer& worldOf(const Renderer& renderer, std::uint32_t world) {
	return world == 0 ? renderer : renderer.beyond[world - 1];
}

static std::string canonicalPath(const std::string& path) {
	return path.empty() ? path : std::filesystem::weakly_canonical(path).string();
}

static std::vector<std::string> worldPaths(const Renderer& renderer) {
	std::vector<std::string> paths = { canonicalPath(renderer.path) };
	for (const Renderer& beyond : renderer.beyond) {
		paths.push_back(beyond.path);
	}
	return paths;
}

static std::vector<std::uint32_t> ledBy(const std::vector<std::string>& paths, std::uint32_t world, const Looks& looks) {
	std::vector<std::uint32_t> leads;
	for (const Portal& portal : looks.portals) {
		const auto found = std::find(paths.begin(), paths.end(), canonicalPath(portal.file));
		if (!portal.file.empty() && found == paths.end()) {
			refusedScene(portal.file + ": the files a scene's portals lead to must be the same at every time");
		}
		leads.push_back(portal.file.empty() ? world : std::uint32_t(found - paths.begin()));
	}
	return leads;
}

static void ledPortals(Renderer& renderer) {
	const std::vector<std::string> paths = worldPaths(renderer);
	renderer.leads                       = ledBy(paths, 0, renderer.file.looks);
	for (std::size_t k = 0; k < renderer.beyond.size(); ++k) {
		renderer.beyond[k].leads = ledBy(paths, std::uint32_t(k + 1), renderer.beyond[k].file.looks);
	}
}

static Camera cameraThrough(const Camera& camera, const PortalMap& map) {
	return Camera {
		.eye      = mappedPoint(map, camera.eye),
		.target   = mappedPoint(map, camera.target),
		.up       = mappedDirection(map, camera.up),
		.fov      = camera.fov,
		.aperture = float(camera.aperture * map.scale),
		.focus    = float(camera.focus * map.scale),
	};
}

static std::optional<Camera> cameraFrom(const Renderer& from, std::uint32_t world) {
	const Looks& looks = from.file.looks;
	for (const Leaf& leaf : from.file.scene.leaves) {
		const std::int32_t portal = looks.materials[leaf.material].portal;
		if (portal >= 0 && from.leads[std::size_t(portal)] == world) {
			return cameraThrough(from.frame.camera, portalMap(leaf, looks.portals[std::size_t(portal)]));
		}
	}
	return std::nullopt;
}

static Camera cameraBeyond(const Renderer& renderer, std::uint32_t world) {
	for (std::uint32_t from = 0; from < world; ++from) {
		const std::optional<Camera> camera = cameraFrom(worldOf(renderer, from), world);
		if (camera) {
			return *camera;
		}
	}
	return renderer.frame.camera;
}

static void frameBeyond(Renderer& renderer) {
	for (Renderer& beyond : renderer.beyond) {
		beyond.frame.change = changedBy(renderer.frame.change, Change::Cut) ? Change::Cut : Change::None;
		sceneAt(beyond, renderer.frame.time);
	}
	ledPortals(renderer);
	for (std::size_t k = 0; k < renderer.beyond.size(); ++k) {
		Renderer& beyond    = renderer.beyond[k];
		beyond.frame.camera = cameraBeyond(renderer, std::uint32_t(k + 1));
		buildWorld(beyond);
		prepareFrame(beyond);
		openedBeyond(beyond);
	}
}

static void closeBeyond(Renderer& renderer) {
	for (Renderer& beyond : renderer.beyond) {
		beyond.drawing.transported = nullptr;
	}
}

int runFrames(Renderer& renderer) {
	openRenderer(renderer);
	while (nextFrame(renderer)) {
		buildWorld(renderer);
		prepareFrame(renderer);
		frameBeyond(renderer);
		drawFrame(renderer);
		closeBeyond(renderer);
		deliverFrame(renderer);
	}
	return closeRenderer(renderer);
}

static Renderer worldRenderer(SceneFile file, const Options& options) {
	checkedNeeds(options);
	const FrameStep step = openingStep(file, options);

	const FrameState frame = {
		.index     = 0,
		.time      = options.time.value_or(0),
		.camera    = file.shot.camera,
		.change    = Change::None,
		.restarted = true,
	};

	const Drawn drawn = {
		.image   = blankImage(0, 0),
		.samples = 0,
		.rounds  = 0,
	};

	Renderer renderer = {
		.file         = std::move(file),
		.options      = options,
		.geometry     = pluginsAt({ options.choices.geometry }, Point::Geometry).front(),
		.transport    = pluginsAt({ options.choices.transport }, Point::Transport).front(),
		.execution    = pluginsAt({ options.choices.execution }, Point::Execution).front(),
		.sources      = pluginsAt(options.sources, Point::Source),
		.sinks        = pluginsAt(options.sinks, Point::Sink),
		.observers    = pluginsAt(options.observers, Point::Observer),
		.preparations = orderedPreparations(builtPlugins(chosenPlugins(options))),
		.stopping     = pluginsAt({ options.choices.stopping }, Point::Stopping).front(),
		.frame        = frame,
		.world        = std::nullopt,
		.step         = step,
		.history      = emptyHistory(),
		.drawn        = drawn,
		.drawing      = idleDrawing(),
		.observing    = noObserving(),
		.states       = States { .held = {} },
		.path         = "",
		.leads        = {},
		.beyond       = {},
	};
	return renderer;
}

static bool readsCamera(const std::string& name) {
	return pluginBuilt(name) && readsOf(pluginNamed(name).reads, Reads::Camera);
}

static Options optionsBeyond(const Options& options) {
	Options beyond   = options;
	beyond.sources   = {};
	beyond.sinks     = {};
	beyond.observers = {};
	std::erase_if(beyond.choices.owned, readsCamera);
	return beyond;
}

static SceneFile sceneBeyond(const Renderer& renderer, const std::string& path) {
	LoadedScene loaded = loadScene(path, renderer.frame.time);
	if (!loaded.error.empty()) {
		refusedScene(loaded.error);
	}
	return reloadedFile(std::move(loaded.file), renderer.options);
}

static std::vector<std::string> portalFiles(const Looks& looks) {
	std::vector<std::string> files;
	for (const Portal& portal : looks.portals) {
		files.push_back(canonicalPath(portal.file));
	}
	return files;
}

static void joinedBeyond(Renderer& renderer, const std::string& file, const Options& options) {
	const std::vector<std::string> paths = worldPaths(renderer);
	if (file.empty() || std::find(paths.begin(), paths.end(), file) != paths.end()) {
		return;
	}
	Renderer beyond = worldRenderer(sceneBeyond(renderer, file), options);
	beyond.path     = file;
	renderer.beyond.push_back(std::move(beyond));
}

static void sharedMemory(Renderer& renderer) {
	const int worlds                = int(renderer.beyond.size()) + 1;
	renderer.options.choices.worlds = worlds;
	for (Renderer& beyond : renderer.beyond) {
		beyond.options.choices.worlds = worlds;
	}
}

static void openedWorlds(Renderer& renderer) {
	const Options options = optionsBeyond(renderer.options);
	for (std::uint32_t world = 0; world <= renderer.beyond.size(); ++world) {
		for (const std::string& file : portalFiles(worldOf(renderer, world).file.looks)) {
			joinedBeyond(renderer, file, options);
		}
	}
	sharedMemory(renderer);
	ledPortals(renderer);
}

Renderer rendererOf(SceneFile file, const Options& options) {
	Renderer renderer = worldRenderer(std::move(file), options);
	renderer.path     = options.arguments.count > 1 ? options.arguments.values[1] : "";
	openedWorlds(renderer);
	return renderer;
}

int render(SceneFile file, const Options& options) {
	Renderer renderer = rendererOf(std::move(file), options);
	return runFrames(renderer);
}

void* stateOf(const Renderer& renderer, const std::string& name) {
	return stateIn(renderer.states, name);
}

void keptState(Renderer& renderer, const std::string& name, std::shared_ptr<void> data) {
	const State state = {
		.name = name,
		.data = std::move(data),
	};

	renderer.states.held.push_back(state);
}

} // namespace kodanuki
