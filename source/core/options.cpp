#include "core/options.h"

#include "syntax/evaluator.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

SceneFile sceneAtOrExit(const std::string& path, double time) {
	LoadedScene loaded = loadScene(path, time);
	if (!loaded.error.empty()) {
		std::fprintf(stderr, "%s\n", loaded.error.c_str());
		std::exit(1);
	}
	return std::move(loaded.file);
}

SceneFile sceneOrExit(const std::string& path) {
	return sceneAtOrExit(path, 0);
}

static UseKey useKey(const std::string& name, UseForm form, const std::vector<std::string>& members, const std::string& meaning) {
	return UseKey {
		.name    = name,
		.form    = form,
		.members = members,
		.meaning = meaning,
	};
}

static std::vector<UseKey> pluginKeys() {
	return {
		useKey("geometry", UseForm::One, { "tree", "sphere_trace" }, "what rays meet: the tree of exact faces, or the scene's field sphere-traced (with execution=single and a sampler without glowing_surfaces and toward_mirrors)"),
		useKey("execution", UseForm::One, { "single", "packets" }, "how rays are traced, one by one or in packets (with geometry=tree); the frame is the same within noise"),
		useKey("stopping", UseForm::One, { "fixed_count", "confidence_interval" }, "when a pixel is done: after --samples, or once its noise is within --tolerance"),
		useKey("detail", UseForm::Joined, { "focus_on_view", "split_hidden_primitives", "split_crowded_leaves" }, "what says how fine the tree's cells must be, besides their distance"),
		useKey("build", UseForm::Joined, { "cut_long_programs", "face_slabs", "shared_coefficients" }, "the build passes that rewrite the tree"),
		useKey("strategy", UseForm::Joined, { "join" }, "how paths are made besides meeting light and aiming at it"),
		useKey("sampler", UseForm::Joined, { "sobol", "highlight_guide", "each_lamp_first", "sky_map", "glowing_surfaces", "toward_mirrors" }, "how numbers, directions and lights are drawn; without any, independent numbers, material directions, one light by contribution, aimed at lamps"),
	};
}

static std::vector<UseKey> loopKeys() {
	return {
		useKey("source", UseForm::Listed, { "scene" }, "where frames come from"),
		useKey("sink", UseForm::Listed, { "file", "frames", "terminal" }, "where frames go"),
		useKey("observer", UseForm::Listed, { "progress", "metrics" }, "what watches the steps"),
	};
}

static std::vector<UseKey> settingKeys() {
	return {
		useKey("faces", UseForm::One, { "on", "off" }, "whether the tree derives exact faces in its cells"),
		useKey("smooth_glass", UseForm::One, { "exact", "lobe" }, "glass of roughness 0: an exact mirror and passage, or the narrowest lobe"),
		useKey("glow_balls", UseForm::One, { "off", "on" }, "whether a glow aim draws toward a ball round each glowing object instead of its cells"),
	};
}

std::vector<UseKey> useKeys() {
	std::vector<UseKey> keys          = pluginKeys();
	const std::vector<UseKey> loop    = loopKeys();
	const std::vector<UseKey> setting = settingKeys();
	keys.insert(keys.end(), loop.begin(), loop.end());
	keys.insert(keys.end(), setting.begin(), setting.end());
	return keys;
}

static UseKey useKeyNamed(const std::string& name) {
	const std::vector<UseKey> keys = useKeys();
	return *std::find_if(keys.begin(), keys.end(), [&](const UseKey& key) {
		return key.name == name;
	});
}

static std::string joinedNames(const std::vector<std::string>& names, const std::string& between) {
	std::string joined;
	for (const std::string& name : names) {
		joined += joined.empty() ? name : between + name;
	}
	return joined;
}

static std::string membersText(const UseKey& key) {
	return key.form == UseForm::One ? joinedNames(key.members, " | ") : "none | any of " + joinedNames(key.members, "+");
}

static std::vector<std::string> ownedKeys() {
	return { "detail", "build", "strategy", "sampler" };
}

static std::vector<std::string> pluginsOfKey(const std::string& key, const std::vector<std::string>& names) {
	std::vector<std::string> plugins;
	for (const std::string& name : names) {
		plugins.push_back(key + "/" + name);
	}
	return plugins;
}

static std::vector<std::string> defaultOwned() {
	std::vector<std::string> owned;
	for (const std::string& key : ownedKeys()) {
		const std::vector<std::string> plugins = pluginsOfKey(key, useKeyNamed(key).members);
		owned.insert(owned.end(), plugins.begin(), plugins.end());
	}
	return owned;
}

Choices defaultChoices() {
	const Region none = {
		.lower = { 0, 0, 0 },
		.size  = { 0, 0, 0 },
	};

	return Choices {
		.geometry    = "geometry/tree",
		.transport   = "transport/paths",
		.execution   = "execution/packets",
		.stopping    = "stopping/confidence_interval",
		.owned       = defaultOwned(),
		.smoothGlass = "exact",
		.worlds      = 1,
		.faces       = true,
		.glowBalls   = false,
		.framed      = false,
		.region      = none,
		.least       = 0,
		.depth       = -1,
		.memory      = 0,
		.threads     = 8,
		.forgiving   = false,
		.keepStale   = false,
		.keepPages   = false,
		.paintWords  = false,
		.reserve     = 0,
	};
}

static std::string takesText(const UseKey& key) {
	return "--use " + key.name + "= takes " + membersText(key) + " (" + key.meaning + ")";
}

[[noreturn]] static void refuse(const std::string& what) {
	std::fprintf(stderr, "kodanuki: %s\n", what.c_str());
	std::exit(1);
}

static std::vector<std::string> namesIn(const std::string& value) {
	std::vector<std::string> names;
	std::size_t start = 0;
	while (value != "none" && start <= value.size()) {
		const std::size_t plus = std::min(value.find('+', start), value.size());
		names.push_back(value.substr(start, plus - start));
		start = plus + 1;
	}
	return names;
}

static std::vector<std::string> inKeyOrder(const UseKey& key, const std::vector<std::string>& named) {
	std::vector<std::string> members;
	for (const std::string& name : key.members) {
		if (std::find(named.begin(), named.end(), name) != named.end()) {
			members.push_back(name);
		}
	}
	return members;
}

static std::vector<std::string> keyMembers(const UseKey& key, const std::string& value) {
	const std::vector<std::string> named = namesIn(value);
	if (key.form == UseForm::One && named.size() != 1) {
		refuse(takesText(key) + ", not " + value);
	}
	for (const std::string& name : named) {
		if (std::find(key.members.begin(), key.members.end(), name) == key.members.end()) {
			refuse(takesText(key) + ", not " + value);
		}
	}
	return key.form == UseForm::Joined ? inKeyOrder(key, named) : named;
}

static std::vector<std::string> ownedAt(const std::vector<std::string>& owned, const std::string& key) {
	std::vector<std::string> plugins;
	for (const std::string& name : owned) {
		if (name.rfind(key + "/", 0) == 0) {
			plugins.push_back(name);
		}
	}
	return plugins;
}

static std::vector<std::string> ownedWith(const std::vector<std::string>& owned, const std::string& key, const std::vector<std::string>& names) {
	std::vector<std::string> next;
	for (const std::string& point : ownedKeys()) {
		const std::vector<std::string> kept = point == key ? pluginsOfKey(key, names) : ownedAt(owned, point);
		next.insert(next.end(), kept.begin(), kept.end());
	}
	return next;
}

static std::string useKeysText() {
	std::vector<std::string> keys;
	for (const UseKey& key : useKeys()) {
		keys.push_back(key.name + "=" + membersText(key));
	}
	return "--use takes " + joinedNames(keys, ", ");
}

static std::optional<UseKey> keyNamedIn(const std::vector<UseKey>& keys, const std::string& name) {
	for (const UseKey& key : keys) {
		if (key.name == name) {
			return key;
		}
	}
	return std::nullopt;
}

static std::string* singleChoice(Choices& choices, const std::string& name) {
	if (name == "geometry") {
		return &choices.geometry;
	}
	if (name == "execution") {
		return &choices.execution;
	}
	return name == "stopping" ? &choices.stopping : nullptr;
}

static void readSettingUse(Choices& choices, const std::string& name, const std::string& member) {
	if (name == "faces") {
		choices.faces = member == "on";
		return;
	}
	if (name == "glow_balls") {
		choices.glowBalls = member == "on";
		return;
	}
	choices.smoothGlass = member;
}

static void readUse(Choices& choices, const std::string& use) {
	const std::size_t equals           = use.find('=');
	const std::string name             = use.substr(0, equals);
	const std::optional<UseKey> plugin = keyNamedIn(pluginKeys(), name);
	const std::optional<UseKey> key    = plugin ? plugin : keyNamedIn(settingKeys(), name);
	if (!key || equals == std::string::npos) {
		refuse(useKeysText() + "; not " + use);
	}
	const std::vector<std::string> names = keyMembers(*key, use.substr(equals + 1));
	std::string* single                  = singleChoice(choices, name);
	if (!plugin) {
		readSettingUse(choices, name, names.front());
	} else if (single) {
		*single = name + "/" + names.front();
	} else {
		choices.owned = ownedWith(choices.owned, name, names);
	}
}

Choices withUse(const Choices& choices, const std::string& use) {
	Choices chosen = choices;
	readUse(chosen, use);
	return chosen;
}

static int splitArgument(const std::string& value) {
	const int split = std::stoi(value);
	if (split != 0 && split != 1 && split != 2 && split != 4 && split != 8) {
		std::fprintf(stderr, "--split: 0, 1, 2, 4 or 8\n");
		std::exit(1);
	}
	return split;
}

static bool readSetting(Shot& shot, char** argv, int& i) {
	const std::string flag = argv[i];
	Render& render         = shot.render;
	if (flag == "--size") {
		render.width  = std::stoi(argv[++i]);
		render.height = std::stoi(argv[++i]);
		return true;
	}
	if (flag == "--seed") {
		render.seed = std::stoi(argv[++i]);
		return true;
	}
	if (flag == "--tolerance") {
		render.tolerance = std::stof(argv[++i]);
		return true;
	}
	if (flag == "--margin") {
		render.margin = std::stof(argv[++i]);
		return true;
	}
	if (flag == "--samples") {
		render.samples = std::stoi(argv[++i]);
		return true;
	}
	if (flag == "--batch") {
		render.batch = std::max(0, std::stoi(argv[++i]));
		return true;
	}
	if (flag == "--split") {
		render.split = splitArgument(argv[++i]);
		return true;
	}
	if (flag == "--surfaces") {
		render.surfaces = std::max(1, std::stoi(argv[++i]));
		return true;
	}
	if (flag == "--collisions") {
		render.collisions = std::max(1, std::stoi(argv[++i]));
		return true;
	}
	return false;
}

static Region regionArgument(char** argv, int at) {
	Region region = {
		.lower = { 0, 0, 0 },
		.size  = { 0, 0, 0 },
	};

	for (int axis = 0; axis < 3; ++axis) {
		region.lower[axis] = std::stod(argv[at + axis]);
		region.size[axis]  = std::stod(argv[at + 3 + axis]) - region.lower[axis];
	}
	return region;
}

static bool readChoice(Choices& choices, const CommandLine& arguments, int& i) {
	const int argc         = arguments.count;
	char** argv            = arguments.values;
	const std::string flag = argv[i];
	if (flag == "--use" && i + 1 < argc) {
		choices = withUse(choices, argv[++i]);
		return true;
	}
	if (flag == "--region" && i + 6 < argc) {
		choices.region = regionArgument(argv, i + 1);
		choices.framed = true;
		i += 6;
		return true;
	}
	if (flag == "--least" && i + 1 < argc) {
		choices.least = std::stod(argv[++i]);
		return true;
	}
	if (flag == "--depth" && i + 1 < argc) {
		choices.depth = std::stoi(argv[++i]);
		return true;
	}
	if (flag == "--memory" && i + 1 < argc) {
		choices.memory = std::max(0.0, std::stod(argv[++i]));
		return true;
	}
	if (flag == "--threads" && i + 1 < argc) {
		choices.threads = std::max(1, std::stoi(argv[++i]));
		return true;
	}
	return false;
}

static Options defaultOptions(const CommandLine& arguments) {
	return Options {
		.sources   = {},
		.sinks     = {},
		.observers = { "observer/progress" },
		.choices   = defaultChoices(),
		.out       = {},
		.pfm       = {},
		.time      = std::nullopt,
		.width     = 0,
		.height    = 0,
		.arguments = arguments,
	};
}

static Options readOutput(const Options& options, const std::string& flag, const std::string& value) {
	Options read = options;
	read.out     = flag == "--out" ? value : read.out;
	read.pfm     = flag == "--pfm" ? value : read.pfm;
	read.time    = flag == "--time" ? std::optional<double>(std::stod(value)) : read.time;
	return read;
}

static std::vector<std::string>* loopPlugins(Options& options, const std::string& point) {
	if (point == "source") {
		return &options.sources;
	}
	if (point == "sink") {
		return &options.sinks;
	}
	return point == "observer" ? &options.observers : nullptr;
}

static bool readPlugins(Options& options, const CommandLine& arguments, int& i) {
	const std::string flag           = arguments.values[i];
	const std::string use            = arguments.values[i + 1];
	const std::string point          = use.substr(0, use.find('='));
	std::vector<std::string>* chosen = loopPlugins(options, point);
	if (flag != "--use" || use.find('=') == std::string::npos || chosen == nullptr) {
		return false;
	}
	*chosen = pluginsOfKey(point, keyMembers(useKeyNamed(point), use.substr(use.find('=') + 1)));
	++i;
	return true;
}

static bool playsClip(const SceneFile& file, const Options& options) {
	return file.shot.clip.duration > 0 && !options.time;
}

static Options withPlugins(const SceneFile& file, const Options& options) {
	Options chosen = options;
	chosen.sources = chosen.sources.empty() ? std::vector<std::string> { "source/scene" } : chosen.sources;
	chosen.sinks   = chosen.sinks.empty() ? std::vector<std::string> { playsClip(file, options) ? "sink/frames" : "sink/file" } : chosen.sinks;
	return chosen;
}

static Options fileSized(const Shot& shot, const Options& options) {
	Options sized = options;
	sized.width   = shot.render.width;
	sized.height  = shot.render.height;
	return sized;
}

Options readOptions(SceneFile& file, const CommandLine& arguments) {
	Options options = defaultOptions(arguments);
	for (int i = 2; i + 1 < arguments.count; ++i) {
		if (readSetting(file.shot, arguments.values, i) || readPlugins(options, arguments, i) || readChoice(options.choices, arguments, i)) {
			continue;
		}
		options = readOutput(options, arguments.values[i], arguments.values[i + 1]);
	}
	options = withPlugins(file, options);
	return fileSized(file.shot, options);
}

double timeArgument(const CommandLine& arguments) {
	for (int i = 2; i + 1 < arguments.count; ++i) {
		if (std::string(arguments.values[i]) == "--time") {
			return std::stod(arguments.values[i + 1]);
		}
	}
	return 0;
}

SceneFile reloadedFile(SceneFile loaded, const Options& options) {
	for (int i = 2; i + 1 < options.arguments.count; ++i) {
		readSetting(loaded.shot, options.arguments.values, i);
	}
	loaded.shot.render.width  = options.width;
	loaded.shot.render.height = options.height;
	return loaded;
}

bool chosenIn(const Choices& choices, const std::string& name) {
	const std::vector<std::string> singles = { choices.geometry, choices.execution, choices.stopping };
	return std::count(singles.begin(), singles.end(), name) > 0 || std::count(choices.owned.begin(), choices.owned.end(), name) > 0;
}

bool switchedByUse(const std::string& name) {
	const std::size_t slash         = name.find('/');
	const std::optional<UseKey> key = keyNamedIn(useKeys(), name.substr(0, slash));
	const std::string member        = slash == std::string::npos ? "" : name.substr(slash + 1);
	return key && std::count(key->members.begin(), key->members.end(), member) > 0;
}

std::vector<std::string> chosenPlugins(const Options& options) {
	const Choices& choices          = options.choices;
	std::vector<std::string> chosen = options.sources;
	chosen.insert(chosen.end(), { choices.transport, choices.geometry, choices.execution, choices.stopping });
	chosen.insert(chosen.end(), choices.owned.begin(), choices.owned.end());
	chosen.insert(chosen.end(), options.sinks.begin(), options.sinks.end());
	chosen.insert(chosen.end(), options.observers.begin(), options.observers.end());
	return chosen;
}

} // namespace kodanuki
