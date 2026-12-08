#include "check.h"
#include "core/options.h"
#include "core/plugin.h"
#include "core/render.h"
#include "plugins/geometry/sphere_trace/sphere_trace.h"
#include "plugins/geometry/tree/build.h"
#include "plugins/geometry/tree/detail.h"
#include "plugins/geometry/tree/walk.h"
#include "shared/command_line.h"
#include "shared/image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

constexpr double genericErrors = 4.5;

const char* genericText = R"(
	render {
		width     = 32;
		height    = 20;
		tolerance = 16;
		samples   = 48;
	}

	surface sphere(r) {
		return length(p) - r;
	}

	surface box(size) {
		let q = abs(p) - size / 2;
		return length(max(q, 0)) + min(max(q.x, max(q.y, q.z)), 0);
	}

	camera {
		eye    = [0, -4, 1.5];
		target = [0, 0, 0.4];
		fov    = 0.7;
	}

	sky gradient {
		zenith  = [0.3, 0.4, 0.7];
		horizon = [0.7, 0.6, 0.5];
		ground  = [0.1, 0.1, 0.1];
	}

	light sphere {
		at     = [1.2, -1, 2];
		radius = 0.3;
		power  = [3, 3, 2.5];
	}

	light quad {
		at     = [-2, -1, 0.2];
		along  = [0, 1.5, 0];
		across = [0, 0, 1.5];
		power  = [2, 2, 3];
	}

	paint(matte([0.6, 0.6, 0.6])) at([0, 0, -0.1]) box([6, 6, 0.2]);
	paint(plastic([0.8, 0.2, 0.1], roughness = 0.3)) at([-0.7, 0, 0.5]) sphere(0.5);
	paint(metal([0.9, 0.9, 0.9], roughness = 0)) at([0.7, 0.4, 0.4]) sphere(0.4);
	paint(glass(refraction = 1.5, roughness = 0)) at([0.1, -0.8, 0.3]) sphere(0.3);
	paint(matte(#000000, glow = #FFD0A0, strength = 4)) at([0.3, 0.9, 1.3]) box([1.2, 0.4, 0.1]);
)";

/**
 * The image mean of a set's runs, and the variance of that mean.
 */
struct GenericSpread {
	std::array<double, 3> mean;
	std::array<double, 3> variance;
};

/**
 * One set's runs: the --use words beyond the reference set's, and the
 * other flags.
 */
struct GenericRun {
	std::vector<std::string> uses;
	std::vector<std::string> flags;
};

static std::string genericPath(const std::string& name) {
	const char* directory = std::getenv("TMPDIR");
	return std::string(directory ? directory : "/tmp") + "/kodanuki_generic_" + name;
}

static std::vector<std::string> referenceUses() {
	return { "geometry=sphere_trace", "execution=single", "stopping=fixed_count", "detail=none", "build=none", "strategy=none", "sampler=none", "observer=none" };
}

static Image readPfm(const std::string& path) {
	std::ifstream in(path, std::ios::binary);
	std::string magic;
	int width    = 0;
	int height   = 0;
	double scale = 0;
	in >> magic >> width >> height >> scale;
	in.get();
	Image image = blankImage(std::max(width, 0), std::max(height, 0));
	in.read(reinterpret_cast<char*>(image.rgb.data()), std::streamsize(image.rgb.size() * sizeof(float)));
	return image;
}

static std::vector<std::string> runWords(const GenericRun& run, int seed) {
	std::vector<std::string> words = { "kodanuki_tests", genericPath("scene.sdf"), "--seed", std::to_string(seed), "--threads", "4" };
	for (const std::string& use : referenceUses()) {
		words.insert(words.end(), { "--use", use });
	}
	for (const std::string& use : run.uses) {
		words.insert(words.end(), { "--use", use });
	}
	words.insert(words.end(), run.flags.begin(), run.flags.end());
	return words;
}

static void drawnRun(const GenericRun& run, int seed) {
	std::vector<std::string> words = runWords(run, seed);
	std::vector<char*> values      = wordValues(words);
	const CommandLine arguments    = {
		.count  = int(values.size()),
		.values = values.data(),
	};
	SceneFile file        = sceneOrExit(words[1]);
	const Options options = readOptions(file, arguments);
	Renderer renderer     = rendererOf(std::move(file), options);
	runFrames(renderer);
}

static Image stillOf(const GenericRun& run, int seed) {
	GenericRun still = run;
	still.flags.insert(still.flags.end(), { "--out", genericPath("image.ppm"), "--pfm", genericPath("image.pfm") });
	drawnRun(still, seed);
	return readPfm(genericPath("image.pfm"));
}

static bool finiteImage(const Image& image) {
	return !image.rgb.empty() && std::all_of(image.rgb.begin(), image.rgb.end(), [](float value) {
		return std::isfinite(value);
	});
}

static GenericSpread spreadOf(const Image& a, const Image& b) {
	GenericSpread spread = {
		.mean     = { 0, 0, 0 },
		.variance = { 0, 0, 0 },
	};

	const double pixels = double(a.width) * a.height;
	for (std::size_t k = 0; k < a.rgb.size() && a.rgb.size() == b.rgb.size(); ++k) {
		const double difference = double(a.rgb[k]) - b.rgb[k];
		spread.mean[k % 3] += (double(a.rgb[k]) + b.rgb[k]) / (2 * pixels);
		spread.variance[k % 3] += difference * difference / (4 * pixels * pixels);
	}
	return spread;
}

static GenericSpread stillSpread(const GenericRun& run) {
	return spreadOf(stillOf(run, 1), stillOf(run, 2));
}

static double farthestErrors(const GenericSpread& a, const GenericSpread& b) {
	double farthest = 0;
	for (int c = 0; c < 3; ++c) {
		const double error = std::sqrt(a.variance[c] + b.variance[c]) + 1e-9;
		const double apart = std::abs(a.mean[c] - b.mean[c]) / error;
		farthest           = apart <= farthest ? farthest : apart;
	}
	return farthest;
}

static bool sameMeans(const GenericSpread& a, const GenericSpread& b) {
	return a.mean == b.mean;
}

static void checkAgrees(const char* what, const GenericSpread& on, const GenericSpread& base) {
	const double errors = farthestErrors(on, base);
	std::printf("generic %s: means %.4f %.4f %.4f against %.4f %.4f %.4f, %.2f standard errors apart\n", what, on.mean[0], on.mean[1], on.mean[2], base.mean[0], base.mean[1], base.mean[2], errors);
	check(errors <= genericErrors, what);
}

struct GenericSets {
	GenericSpread reference;
	GenericSpread tree;
};

static void checkExecutionPoint(const GenericSets& sets) {
	checkAgrees("Execution: execution/packets keeps the mean of the reference set with geometry/tree", stillSpread(GenericRun { .uses = { "geometry=tree", "execution=packets" }, .flags = {} }), sets.tree);
}

static void checkChanged(const char* what, const GenericSpread& on, const GenericSpread& base) {
	checkAgrees(what, on, base);
	check(!sameMeans(on, base), "a Stopping, Sampler or Strategy plugin changes the frame it is compared on");
}

static void checkStoppingPoint(const GenericSets& sets) {
	checkChanged("Stopping: stopping/confidence_interval keeps the mean of the reference set", stillSpread(GenericRun { .uses = { "stopping=confidence_interval" }, .flags = {} }), sets.reference);
}

static void checkSamplerPoint(const GenericSets& sets) {
	for (const std::string member : { "sobol", "highlight_guide", "each_lamp_first", "sky_map" }) {
		const std::string what = "Sampler: sampler/" + member + " keeps the mean of the reference set";
		checkChanged(what.c_str(), stillSpread(GenericRun { .uses = { "sampler=" + member }, .flags = {} }), sets.reference);
	}
	checkChanged("Sampler: sampler/glowing_surfaces keeps the mean of the reference set with geometry/tree", stillSpread(GenericRun { .uses = { "geometry=tree", "sampler=glowing_surfaces" }, .flags = {} }), sets.tree);
}

static void checkStrategyPoint(const GenericSets& sets) {
	checkChanged("Strategy: strategy/join keeps the mean of the reference set with geometry/tree and sampler/toward_mirrors", stillSpread(GenericRun { .uses = { "geometry=tree", "sampler=toward_mirrors", "strategy=join" }, .flags = {} }), sets.tree);
}

static void checkGeometryImage(const GenericSets& sets) {
	checkAgrees("Geometry: geometry/tree keeps the mean of the reference set", sets.tree, sets.reference);
}

static Image lastClipFrame(int frames, int seed) {
	std::ofstream(genericPath("scene.sdf")) << genericText << "\nclip {\n\tduration = " << frames << ";\n\trate     = 1;\n}\n";
	const GenericRun run = {
		.uses  = {},
		.flags = { "--samples", "1", "--out", genericPath("frames") },
	};
	drawnRun(run, seed);
	std::ofstream(genericPath("scene.sdf")) << genericText;
	char name[32];
	std::snprintf(name, sizeof(name), "/frame-%04d.pfm", frames - 1);
	return readPfm(genericPath("frames") + name);
}

static void checkClipContinues() {
	constexpr int frames        = 16;
	const GenericSpread clipped = spreadOf(lastClipFrame(frames, 1), lastClipFrame(frames, 2));
	const GenericSpread still   = stillSpread(GenericRun { .uses = {}, .flags = { "--samples", std::to_string(frames) } });
	checkAgrees("Clip: the last of 16 frames of one sample, the scene unchanged, keeps the mean of a still frame of 16 samples", clipped, still);
	check(sameMeans(clipped, still), "Clip: each frame of an unchanged clip continues every pixel's estimate, so its last frame of 16 is the still of 16 samples");
}

static void checkBiasedRun(const std::string& name) {
	const std::string what = "Biased: " + name + " runs and its frame stays finite";
	check(finiteImage(stillOf(GenericRun { .uses = {}, .flags = {} }, 1)), what.c_str());
}

static void checkBiasedPlugins() {
	for (const Plugin& plugin : everyPlugin()) {
		if (plugin.effect == Effect::Biased) {
			checkBiasedRun(plugin.name);
		}
	}
}

/**
 * How many rays a Geometry comparison sends and how many of them
 * disagree.
 */
struct GenericHits {
	std::size_t rays;
	std::size_t hits;
	std::size_t apart;
};

static std::vector<Ray> genericRays(const SceneFile& file) {
	const Lens lens = lensOf(file.shot.camera, file.shot.render);
	std::vector<Ray> rays;
	std::mt19937 random(5);
	std::uniform_real_distribution<double> unit(0, 1);
	for (int k = 0; k < 4000; ++k) {
		rays.push_back(pixelRay(lens, int(unit(random) * lens.width), int(unit(random) * lens.height)));
	}
	return rays;
}

static void scoredRay(GenericHits& score, const Geometry& tree, const Geometry& traced, const Ray& ray) {
	const Hit a = intersect(tree, ray);
	const Hit b = intersect(traced, ray);
	score.rays += 1;
	score.hits += a.kind != HitKind::Missed ? 1 : 0;
	const bool both    = a.kind != HitKind::Missed && b.kind != HitKind::Missed;
	const bool neither = a.kind == HitKind::Missed && b.kind == HitKind::Missed;
	score.apart += neither || (both && std::abs(a.distance - b.distance) <= 2e-3) ? 0 : 1;
}

static GenericHits hitScore(const SceneFile& file, const TestTree& tree) {
	const Geometry built    = treeGeometry(file.scene, tree.tree);
	const SphereWorld world = openWorld(file.scene);
	const Geometry traced   = sphereGeometry(file.scene, treeOf(built).region, world);
	GenericHits score       = { .rays = 0, .hits = 0, .apart = 0 };
	for (const Ray& ray : genericRays(file)) {
		scoredRay(score, built, traced, ray);
	}
	return score;
}

static void checkHits(const std::string& what, const SceneFile& file, const TestTree& tree) {
	const GenericHits score = hitScore(file, tree);
	std::printf("generic Geometry %s: %zu of %zu rays hit, %zu apart from sphere tracing\n", what.c_str(), score.hits, score.rays, score.apart);
	check(score.hits > score.rays / 2 && score.apart * 500 <= score.rays, ("Geometry: geometry/tree with " + what + " meets what sphere tracing meets, within the tolerance").c_str());
}

static TestTree detailedTree(const SceneFile& file, const std::vector<DetailMember>& members) {
	const ObjectBoxes boxes = objectBoxes(file.scene, 4);
	const Region region     = boxedRegion(boxes.boxes, file.shot);
	const Detail detail     = testDetail(file, region, members);

	const std::vector<PassMember> none = {};

	const LazyInput input = {
		.scene     = file.scene,
		.detail    = detail,
		.passes    = none,
		.boxes     = boxes,
		.region    = region,
		.depthCap  = depthCapOf(region, detail.least),
		.workers   = 4,
		.faces     = true,
		.memory    = std::size_t(1) << 40,
		.forgiving = false,
		.keepStale = false,
		.keepPages = false,
		.reserve   = 0,
	};

	return TestTree {
		.detail = detail,
		.tree   = openedTree(input),
	};
}

static void checkGeometryPoint() {
	SceneFile file          = sceneOrExit(genericPath("scene.sdf"));
	file.shot.render.width  = 320;
	file.shot.render.height = 200;
	checkHits("every Detail and Build member", file, testTree(file, 4));
	for (const std::string name : { "by_distance", "focus_on_view", "split_hidden_primitives", "split_crowded_leaves" }) {
		checkHits("the Detail member " + name + " alone", file, detailedTree(file, { DetailMember::ByDistance, *detailMemberNamed(name) }));
	}
	for (const PassMember pass : defaultPassMembers()) {
		checkHits("one Build member", file, passedTestTree(file, { pass }, 4));
	}
}

/**
 * One plugin a config names, and whether it is on.
 */
struct ConfigPlugin {
	std::string name;
	bool on;
};

static std::vector<ConfigPlugin> configPlugins(const std::filesystem::path& path) {
	std::ifstream in(path);
	std::vector<ConfigPlugin> named;
	std::string line;
	while (std::getline(in, line)) {
		const std::size_t close = line.find('"', 1);
		if (!line.empty() && line[0] == '"' && close != std::string::npos) {
			named.push_back(ConfigPlugin { .name = line.substr(1, close - 1), .on = line.find("true", close) != std::string::npos });
		}
	}
	return named;
}

static bool namedIn(const std::vector<ConfigPlugin>& named, const std::string& name) {
	return std::any_of(named.begin(), named.end(), [&](const ConfigPlugin& one) {
		return one.name == name;
	});
}

static bool onWith(const std::vector<ConfigPlugin>& named, bool (*refused)(const Plugin& plugin)) {
	return std::any_of(named.begin(), named.end(), [&](const ConfigPlugin& one) {
		return one.on && pluginBuilt(one.name) && refused(pluginNamed(one.name));
	});
}

static bool biased(const Plugin& plugin) {
	return plugin.effect == Effect::Biased;
}

static bool preparing(const Plugin& plugin) {
	return plugin.hooks.prepareFrame != nullptr;
}

static void checkConfig(const std::filesystem::path& path) {
	const std::vector<ConfigPlugin> named = configPlugins(path);
	const std::string name                = path.filename().string();
	for (const Plugin& plugin : everyPlugin()) {
		check(namedIn(named, plugin.name), ("every plugin is named in " + name + ", on or off").c_str());
	}
	if (name == "render_final.toml" || name == "reference.toml") {
		check(!onWith(named, biased), (name + " turns on no plugin whose effect is Biased").c_str());
	}
	if (name == "reference.toml") {
		check(!onWith(named, preparing), "reference.toml turns on no plugin that prepares the frame");
	}
}

static void checkConfigs() {
	const std::filesystem::path configs = "target/configs";
	check(std::filesystem::is_regular_file(configs / "reference.toml"), "the tests run in the repository, which holds target/configs/reference.toml");
	for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(configs)) {
		if (entry.path().extension() == ".toml") {
			checkConfig(entry.path());
		}
	}
}

const char* portalStart = R"(
	render {
		width     = 32;
		height    = 20;
		tolerance = 16;
		samples   = 48;
		far       = 1000;
	}

	surface sphere(r) {
		return length(p) - r;
	}

	surface box(size) {
		let q = abs(p) - size / 2;
		return length(max(q, 0)) + min(max(q.x, max(q.y, q.z)), 0);
	}

	camera {
		eye    = [0, -4, 1.5];
		target = [0, 0, 0.4];
		fov    = 0.7;
	}

)";

const char* portalRoom = R"(
	sky gradient {
		zenith  = [0.3, 0.4, 0.7];
		horizon = [0.7, 0.6, 0.5];
		ground  = [0.1, 0.1, 0.1];
	}

	light sphere {
		at     = [1.5, -1, 3] + D;
		radius = 0.3;
		power  = [3, 3, 2.5];
	}

	paint(matte([0.6, 0.6, 0.6])) at([0, 0, -0.1] + D) box([6, 6, 0.2]);
	paint(plastic([0.8, 0.2, 0.1], roughness = 0.3)) at([-0.7, 0, 0.5] + D) sphere(0.5);
	paint(metal([0.9, 0.9, 0.9], roughness = 0)) at([0.7, 0.4, 0.4] + D) sphere(0.4);
	paint(matte(#000000, glow = #FFD0A0, strength = 4)) at([0.3, 0.9, 1.3] + D) box([1.2, 0.4, 0.1]);
)";

const char* portalPair = R"(
	let A = [0, -3.5, 0];

	at(A) paint(portal(at = A + D)) box([40, 0.05, 40]);
	at(A + D) paint(portal(at = A)) box([40, 0.05, 40]);
)";

const char* portalInPlace = R"(
	at([0, -3.5, 0]) paint(portal(at = [0, -3.5, 0])) box([40, 0.05, 40]);
)";

const char* portalAway = R"(
	sky gradient {
		zenith  = [0, 9, 0];
		horizon = [0, 9, 0];
		ground  = [0, 9, 0];
	}

	paint(portal("kodanuki_generic_far.sdf", at = [0, -3.5, 0])) at([0, -3.5, 0]) box([40, 0.05, 40]);
)";

static GenericSpread sceneSpread(const std::string& text, const GenericRun& run) {
	std::ofstream(genericPath("scene.sdf")) << text;
	return stillSpread(run);
}

static void checkPortalPair(const char* what, const GenericRun& run) {
	const std::string here   = std::string(portalStart) + "let D = [0, 0, 0];" + portalRoom;
	const std::string beyond = std::string(portalStart) + "let D = [0, 200, 0];" + portalRoom + portalPair;
	const GenericSpread seen = sceneSpread(here, run);
	checkAgrees(what, sceneSpread(beyond, run), seen);
}

static void checkPortalInPlace(const char* what, const GenericRun& run) {
	const std::string here   = std::string(portalStart) + "let D = [0, 0, 0];" + portalRoom;
	const GenericSpread seen = sceneSpread(here, run);
	checkAgrees(what, sceneSpread(here + portalInPlace, run), seen);
}

static void checkPortalAway(const char* what, const GenericRun& run) {
	const std::string room = std::string(portalStart) + "let D = [0, 0, 0];" + portalRoom;
	std::ofstream(genericPath("far.sdf")) << room;
	const GenericSpread seen = sceneSpread(room, run);
	checkAgrees(what, sceneSpread(std::string(portalStart) + portalAway, run), seen);
}

static void checkPortals() {
	const GenericRun reference = {
		.uses  = {},
		.flags = {},
	};

	const GenericRun packets = {
		.uses  = { "geometry=tree", "execution=packets" },
		.flags = {},
	};

	checkPortalPair("Portals: a pair of portals in one world shows what stands behind the other", reference);
	checkPortalInPlace("Portals: a portal onto its own place changes nothing through the tree in packets", packets);
	checkPortalAway("Portals: a portal into another file shows that file's world and lighting", reference);
	checkPortalAway("Portals: a portal into another file shows the same through the tree in packets", packets);
}

void checkGeneric() {
	checkConfigs();
	std::ofstream(genericPath("scene.sdf")) << genericText;
	checkGeometryPoint();
	const GenericSets sets = {
		.reference = stillSpread(GenericRun { .uses = {}, .flags = {} }),
		.tree      = stillSpread(GenericRun { .uses = { "geometry=tree" }, .flags = {} }),
	};

	checkGeometryImage(sets);
	checkExecutionPoint(sets);
	checkStoppingPoint(sets);
	checkSamplerPoint(sets);
	checkStrategyPoint(sets);
	checkClipContinues();
	checkBiasedPlugins();
	checkPortals();
}

} // namespace kodanuki
