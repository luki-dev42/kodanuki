#include "core/frame.h"
#include "plugins/geometry/tree/build.h"
#include "plugins/geometry/tree/detail.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/pass.h"
#include "plugins/geometry/tree/tree.h"
#include "plugins/geometry/tree/walk.h"
#include "plugins/transport/paths/paths.h"
#include "sdf/scene.h"
#include "shared/parallel.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace kodanuki;

constexpr double slopeStep = 1e-6;

using Clock = std::chrono::steady_clock;

struct NormalsRow {
	const Geometry& geometry;
	const Lens& lens;
	int y;
};

static std::vector<float> normalsRow(const NormalsRow& row) {
	std::vector<float> values(std::size_t(row.lens.width) * 3, 0.0f);
	for (int x = 0; x < row.lens.width; ++x) {
		const Hit hit  = intersect(row.geometry, pixelRay(row.lens, x, row.y));
		const bool met = hit.kind != HitKind::Missed;
		for (int i = 0; i < 3; ++i) {
			values[std::size_t(x) * 3 + std::size_t(i)] = met ? float(math::component(hit.normal, i)) * 0.5f + 0.5f : 0.0f;
		}
	}
	return values;
}

static Image normalsImage(const Geometry& geometry, const Lens& lens, int threads) {
	Image image = blankImage(lens.width, lens.height);
	inParallel(threads, std::size_t(lens.height), [&](std::size_t y) {
		const NormalsRow row = {
			.geometry = geometry,
			.lens     = lens,
			.y        = int(y),
		};

		const std::vector<float> values = normalsRow(row);
		std::copy(values.begin(), values.end(), image.rgb.begin() + std::ptrdiff_t(values.size() * y));
	});

	return image;
}

struct StatsOptions {
	std::vector<DetailMember> members;
	std::vector<PassMember> passes;
	bool faces;
	bool framed;
	Region region;
	double least;
	int depth;
	int threads;
	std::string normals;
	int traces;
	bool speed;
};

struct Model {
	const SceneFile& file;
	const Detail& detail;
	const Geometry& geometry;
};

struct Truth {
	bool found;
	double t;
	bool deep;
};

struct Score {
	std::size_t hits;
	std::size_t floor;
	std::size_t off;
	std::size_t missed;
	std::size_t late;
	std::size_t deep;
	double worst;
};

static double secondsSince(const Clock::time_point& start) {
	return std::chrono::duration<double>(Clock::now() - start).count();
}

static double peakMegabytes() {
	std::ifstream status("/proc/self/status");
	std::string line;
	while (std::getline(status, line)) {
		if (line.rfind("VmHWM:", 0) == 0) {
			return std::stod(line.substr(6)) / 1024.0;
		}
	}
	return 0;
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

static std::vector<DetailMember> membersOf(const std::string& value) {
	std::vector<DetailMember> members;
	for (const std::string& name : namesIn(value)) {
		const std::optional<DetailMember> member = detailMemberNamed(name);
		if (!member) {
			std::fprintf(stderr, "unknown detail member %s\n", name.c_str());
			std::exit(1);
		}
		members.push_back(*member);
	}
	return members;
}

static std::vector<PassMember> passesOf(const std::string& value) {
	std::vector<PassMember> members;
	for (const std::string& name : namesIn(value)) {
		const std::optional<PassMember> member = passMemberNamed(name);
		if (!member) {
			std::fprintf(stderr, "unknown pass member %s\n", name.c_str());
			std::exit(1);
		}
		members.push_back(*member);
	}
	std::sort(members.begin(), members.end());
	return members;
}

static Region noRegion() {
	return Region {
		.lower = { 0, 0, 0 },
		.size  = { 0, 0, 0 },
	};
}

static StatsOptions optionsOf(int argc, char** argv, Shot& shot) {
	StatsOptions options = {
		.members = defaultDetailMembers(),
		.passes  = defaultPassMembers(),
		.faces   = true,
		.framed  = false,
		.region  = noRegion(),
		.least   = 0,
		.depth   = -1,
		.threads = 8,
		.normals = {},
		.traces  = 0,
		.speed   = false,
	};

	for (int i = 2; i < argc; ++i) {
		const std::string flag = argv[i];
		if (flag == "--size") {
			shot.render.width  = std::atoi(argv[++i]);
			shot.render.height = std::atoi(argv[++i]);
		}
		if (flag == "--tolerance") {
			shot.render.tolerance = std::stof(argv[++i]);
		}
		if (flag == "--use") {
			const std::string use = argv[++i];
			options.faces         = use == "faces=off" ? false : options.faces;
			options.members       = use.rfind("detail=", 0) == 0 ? membersOf(use.substr(7)) : options.members;
			options.passes        = use.rfind("build=", 0) == 0 ? passesOf(use.substr(6)) : options.passes;
		}
		if (flag == "--region") {
			for (int axis = 0; axis < 3; ++axis) {
				options.region.lower[axis] = std::stod(argv[i + 1 + axis]);
				options.region.size[axis]  = std::stod(argv[i + 4 + axis]) - options.region.lower[axis];
			}
			options.framed = true;
			i += 6;
		}
		if (flag == "--least") {
			options.least = std::stod(argv[++i]);
		}
		if (flag == "--depth") {
			options.depth = std::atoi(argv[++i]);
		}
		if (flag == "--threads") {
			options.threads = std::atoi(argv[++i]);
		}
		if (flag == "--normals") {
			options.normals = argv[++i];
		}
		if (flag == "--trace") {
			options.traces = std::atoi(argv[++i]);
		}
		if (flag == "--speed") {
			options.speed = true;
		}
	}
	return options;
}

static double megabytesOf(std::size_t count, std::size_t size) {
	return double(count * size) / 1048576.0;
}

static std::uint64_t mixedBytes(std::uint64_t hash, const void* data, std::size_t size) {
	const unsigned char* bytes = static_cast<const unsigned char*>(data);
	for (std::size_t i = 0; i < size; ++i) {
		hash = (hash ^ bytes[i]) * 0x100000001B3ull;
	}
	return hash;
}

static std::uint64_t leafFingerprint(const Tree& tree, const PlacedLeaf& leaf) {
	const std::uint32_t place[5] = { std::uint32_t(leaf.level), leaf.place[0], leaf.place[1], leaf.place[2], std::uint32_t(leaf.entry.kind) };
	const std::uint64_t hash     = mixedBytes(0xCBF29CE484222325ull, place, sizeof(place));
	if (leaf.entry.kind != CellKind::Surface) {
		return hash;
	}
	const SurfaceLeaf& surface  = tree.surfaces[leaf.entry.payload];
	const std::uint32_t held[2] = { surface.loosened, std::uint32_t(surface.kind) };
	const std::uint32_t* run    = tree.runs.data() + surface.run;
	return mixedBytes(mixedBytes(hash, held, sizeof(held)), run, faceOffsets(run).back() * sizeof(std::uint32_t));
}

static std::uint64_t treeFingerprint(const Tree& tree) {
	std::vector<std::uint64_t> leaves;
	for (const PlacedLeaf& leaf : placedLeaves(tree)) {
		leaves.push_back(leafFingerprint(tree, leaf));
	}
	std::sort(leaves.begin(), leaves.end());
	return mixedBytes(0xCBF29CE484222325ull, leaves.data(), leaves.size() * sizeof(std::uint64_t));
}

static std::size_t keptCount(const Tree& tree, const ProgramCut& cut) {
	std::size_t kept = 0;
	for (std::uint32_t r = 0; r < cut.ranges; ++r) {
		kept += tree.cutSteps[cut.first + 2 * r + 1] - tree.cutSteps[cut.first + 2 * r];
	}
	return kept;
}

static double meanLeafSteps(const Scene& scene, const Tree& tree) {
	double steps = 0;
	for (const SurfaceLeaf& leaf : tree.surfaces) {
		const ProgramList& list = tree.lists[leaf.programs];
		for (std::uint32_t k = 0; k < list.count; ++k) {
			const ProgramReference& reference = tree.references[list.first + k];
			steps += double(reference.source == ProgramSource::Cut ? keptCount(tree, tree.cuts[reference.index]) : scene.objectPrograms[reference.index].steps.size());
		}
	}
	return tree.surfaces.empty() ? 0 : steps / double(tree.surfaces.size());
}

static void printPrograms(const Scene& scene, const Tree& tree) {
	std::size_t steps    = 0;
	std::size_t ranges   = 0;
	std::size_t rerouted = 0;
	for (const ProgramCut& cut : tree.cuts) {
		steps += keptCount(tree, cut);
		ranges += cut.ranges;
		rerouted += cut.rerouted;
	}
	const double megabytes = megabytesOf(tree.cuts.size(), sizeof(ProgramCut)) + megabytesOf(tree.cutSteps.size(), sizeof(std::uint16_t));
	std::printf("cuts %zu (%zu kept steps in %zu runs, %zu rerouted, %.3f MB); a surface leaf's programs hold %.1f steps on average\n", tree.cuts.size(), steps, ranges, rerouted, megabytes, meanLeafSteps(scene, tree));
}

static void printDedup(const Tree& tree) {
	std::unordered_map<std::uint64_t, int> runs;
	std::size_t runWords = 0, uniqueRunWords = 0;
	std::unordered_map<std::uint32_t, int> seenRun;
	for (const SurfaceLeaf& leaf : tree.surfaces) {
		if (seenRun[leaf.run]++) {
			continue;
		}
		const std::uint32_t* run = tree.runs.data() + leaf.run;
		const std::size_t words  = faceOffsets(run).back();
		runWords += words;
		if (runs[mixedBytes(0xCBF29CE484222325ull, run, words * 4)]++ == 0) {
			uniqueRunWords += words;
		}
	}
	std::unordered_map<std::uint64_t, int> cuts;
	std::vector<std::uint64_t> cutHash;
	std::size_t uniqueCutBytes = 0;
	for (const ProgramCut& cut : tree.cuts) {
		const std::uint32_t head[4] = { cut.object, cut.ranges, cut.rerouted, cut.result };
		const std::size_t entries   = 2 * (std::size_t(cut.ranges) + cut.rerouted);
		const std::uint64_t hash    = mixedBytes(mixedBytes(0xCBF29CE484222325ull, head, 16), tree.cutSteps.data() + cut.first, entries * 2);
		cutHash.push_back(hash);
		if (cuts[hash]++ == 0) {
			uniqueCutBytes += 16 + entries * 2;
		}
	}
	std::unordered_map<std::uint64_t, int> lists;
	std::size_t uniqueListBytes = 0;
	for (const ProgramList& list : tree.lists) {
		std::uint64_t hash = 0xCBF29CE484222325ull;
		for (std::uint32_t k = 0; k < list.count; ++k) {
			const ProgramReference& r = tree.references[list.first + k];
			const std::uint64_t one   = r.source == ProgramSource::Cut ? cutHash[r.index] : r.index;
			hash                      = mixedBytes(hash, &one, 8);
		}
		if (lists[hash]++ == 0) {
			uniqueListBytes += 8 + 8 * list.count;
		}
	}
	std::printf("dedup: runs %zu distinct offsets, %.3f MB named, %zu unique %.3f MB; cuts %zu unique of %zu, %.3f MB; lists %zu unique of %zu, %.3f MB\n", seenRun.size(), double(runWords) * 4 / 1048576, runs.size(), double(uniqueRunWords) * 4 / 1048576, cuts.size(), tree.cuts.size(), double(uniqueCutBytes) / 1048576, lists.size(), tree.lists.size(), double(uniqueListBytes) / 1048576);
}

static void printStats(const Tree& tree, double seconds) {
	const TreeStats s = treeStats(tree);
	std::printf("build %.3f s; octree cells %zu: branch %zu, empty %zu, filled %zu, surface %zu (one patch %zu, floor %zu)\n", seconds, s.cells, s.branches, s.empty, s.solids, s.surfaces, s.patched, s.floors);
	std::printf("packed nodes %zu; faces: plane %zu, quadric %zu, patch %zu, ring %zu; surface leaves by faces 1..8: %zu %zu %zu %zu %zu %zu %zu %zu\n", s.nodes, s.faces[0], s.faces[1], s.faces[2], s.faces[3], s.byCount[1], s.byCount[2], s.byCount[3], s.byCount[4], s.byCount[5], s.byCount[6], s.byCount[7], s.byCount[8]);
	std::printf("tree %.3f MB: nodes %.3f, surface leaves %.3f, solid leaves %.3f, runs %.3f, lists %zu (%zu references)\n", s.megabytes, megabytesOf(tree.nodes.size(), sizeof(PackedNode)), megabytesOf(tree.surfaces.size(), sizeof(SurfaceLeaf)), megabytesOf(tree.solids.size(), sizeof(SolidLeaf)), megabytesOf(tree.runs.size(), 4), tree.lists.size(), tree.references.size());
	printDedup(tree);
	std::printf("fingerprint %016llx\n", static_cast<unsigned long long>(treeFingerprint(tree)));
}

static double modelField(const Model& model, const math::Vector& p) {
	return cellField(model.file.scene.objectPrograms, p);
}

static math::Vector rayPoint(const Ray& ray, double t) {
	return ray.origin + ray.direction * t;
}

static bool goesDeep(const Model& model, const Ray& ray, double t) {
	const double tolerance = pointTolerance(model.detail, rayPoint(ray, t)) + model.detail.least;
	double lowest          = 0;
	for (int k = 1; k <= 8; ++k) {
		lowest = std::min(lowest, modelField(model, rayPoint(ray, t + k * tolerance)));
	}
	return lowest < -1.5 * tolerance;
}

static Truth traced(const Model& model, const Ray& ray) {
	const double reach = 4 * (treeOf(model.geometry).region.size[0] + treeOf(model.geometry).region.size[1] + treeOf(model.geometry).region.size[2]);
	double t           = 0;
	for (int i = 0; i < 20000 && t < reach; ++i) {
		const double d = modelField(model, rayPoint(ray, t));
		if (d < 1e-7) {
			return Truth {
				.found = true,
				.t     = t,
				.deep  = goesDeep(model, ray, t),
			};
		}
		t += d;
	}
	return Truth {
		.found = false,
		.t     = 0,
		.deep  = false,
	};
}

static double slopeAlong(const Model& model, const math::Vector& at, const math::Vector& step) {
	return (modelField(model, at + step) - modelField(model, at - step)) / (2 * slopeStep);
}

static double facingAt(const Model& model, const Ray& ray, double t) {
	const math::Vector at       = rayPoint(ray, t);
	const math::Vector stepX    = { slopeStep, 0, 0 };
	const math::Vector stepY    = { 0, slopeStep, 0 };
	const math::Vector stepZ    = { 0, 0, slopeStep };
	const math::Vector gradient = { slopeAlong(model, at, stepX), slopeAlong(model, at, stepY), slopeAlong(model, at, stepZ) };
	const double along          = math::dot(gradient, ray.direction);
	return std::max(std::abs(along) / std::max(math::length(gradient), 1e-12), 0.05);
}

static void scoreRay(Score& score, const Model& model, const Ray& ray) {
	const Truth truth = traced(model, ray);
	const Hit hit     = intersect(model.geometry, ray);
	if (hit.kind != HitKind::Missed && hit.leafKind == LeafKind::Floor) {
		score.floor += 1;
		return;
	}
	if (hit.kind != HitKind::Missed) {
		const math::Vector p   = rayPoint(ray, hit.distance);
		const double tolerance = pointTolerance(model.detail, p);
		const double off       = std::abs(modelField(model, p));
		score.hits += 1;
		score.off += off <= tolerance * 1.01 + 1e-6 ? 0 : 1;
		score.worst = std::max(score.worst, off / tolerance);
	}
	if (!truth.found || !truth.deep) {
		return;
	}
	const double allowance = (pointTolerance(model.detail, rayPoint(ray, truth.t)) + model.detail.least) / facingAt(model, ray, truth.t);
	score.deep += 1;
	score.missed += hit.kind != HitKind::Missed ? 0 : 1;
	score.late += hit.kind != HitKind::Missed && hit.distance > truth.t + allowance ? 1 : 0;
}

static Score noScore() {
	return Score {
		.hits   = 0,
		.floor  = 0,
		.off    = 0,
		.missed = 0,
		.late   = 0,
		.deep   = 0,
		.worst  = 0,
	};
}

static Score summed(const std::vector<Score>& scores) {
	Score total = noScore();
	for (const Score& s : scores) {
		total.hits += s.hits;
		total.floor += s.floor;
		total.off += s.off;
		total.missed += s.missed;
		total.late += s.late;
		total.deep += s.deep;
		total.worst = std::max(total.worst, s.worst);
	}
	return total;
}

static void traceCheck(const Model& model, int count, int threads) {
	const Lens lens = lensOf(model.file.shot.camera, model.file.shot.render);
	std::vector<Ray> rays;
	std::mt19937 random(21);
	std::uniform_int_distribution<int> column(0, lens.width - 1);
	std::uniform_int_distribution<int> row(0, lens.height - 1);
	for (int s = 0; s < count; ++s) {
		rays.push_back(pixelRay(lens, column(random), row(random)));
	}
	std::vector<Score> scores(rays.size(), noScore());
	std::atomic<std::size_t> next = 0;
	std::vector<std::thread> pool;
	for (int k = 0; k < threads; ++k) {
		pool.emplace_back([&]() {
			for (std::size_t i = next++; i < rays.size(); i = next++) {
				scoreRay(scores[i], model, rays[i]);
			}
		});
	}
	for (std::thread& thread : pool) {
		thread.join();
	}
	const Score total = summed(scores);
	std::printf("trace %d camera rays: %zu held hits (%zu at floor leaves skipped), %zu deep true hits; off the tolerance %zu (worst %.3f tolerances), missed %zu, late %zu\n", count, total.hits, total.floor, total.deep, total.off, total.worst, total.missed, total.late);
}

static double raysPerSecond(const Geometry& geometry, const Lens& lens, int threads) {
	const Clock::time_point start = Clock::now();
	normalsImage(geometry, lens, threads);
	return double(lens.width) * double(lens.height) / secondsSince(start);
}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: kodanuki_tree_stats scene.sdf [--size w h] [--tolerance t] [--use faces=off] [--use detail=none|a+b...] [--use build=none|a+b...] [--region lx ly lz hx hy hz] [--least e] [--depth n] [--threads n] [--normals out.ppm] [--trace rays] [--speed]\n");
		return 1;
	}
	SceneFile file             = sceneOrExit(argv[1]);
	const Scene& scene         = file.scene;
	const StatsOptions options = optionsOf(argc, argv, file.shot);
	std::size_t steps          = 0;
	for (const Program& program : scene.objectPrograms) {
		steps += program.steps.size();
	}
	std::printf("%zu objects, %zu leaves, %zu steps in the object programs (%.1f MB)\n", scene.objectPrograms.size(), scene.leaves.size(), steps, double(steps * sizeof(Step)) / 1048576.0);
	const Clock::time_point at = Clock::now();
	const ObjectBoxes boxes    = objectBoxes(scene, options.threads);
	const Region region        = options.framed ? options.region : boxedRegion(boxes.boxes, file.shot);
	const double searched      = secondsSince(at);

	const SceneDetailQuery query = {
		.scene   = scene,
		.shot    = file.shot,
		.region  = region,
		.members = options.members,
	};

	Detail detail   = sceneDetail(query);
	detail.least    = options.least > 0 ? options.least : detail.least;
	const int depth = options.depth >= 0 ? options.depth : depthCapOf(region, detail.least);
	std::printf("%s at %dx%d: region lower %.4f %.4f %.4f size %.4f %.4f %.4f (%s, %.3f s), least %g, depth cap %d, share %.4f, faces %s, %zu detail members, %d threads\n", argv[1], file.shot.render.width, file.shot.render.height, region.lower[0], region.lower[1], region.lower[2], region.size[0], region.size[1], region.size[2], options.framed ? "given" : "from the object boxes", searched, detail.least, depth, detail.share, options.faces ? "on" : "off", detail.members.size(), options.threads);

	const LazyInput input = {
		.scene     = scene,
		.detail    = detail,
		.passes    = options.passes,
		.boxes     = boxes,
		.region    = region,
		.depthCap  = depth,
		.workers   = options.threads,
		.faces     = options.faces,
		.memory    = std::size_t(1) << 40,
		.forgiving = false,
		.keepStale = false,
		.keepPages = false,
		.reserve   = 0,
	};

	const Clock::time_point start = Clock::now();
	Tree tree                     = lazyTree(input);
	openEveryCell(tree, options.threads);
	printStats(tree, secondsSince(start));
	printPrograms(scene, tree);
	std::printf("peak resident %.1f MB\n", peakMegabytes());

	const Geometry geometry = treeGeometry(scene, tree);

	const Model model = {
		.file     = file,
		.detail   = detail,
		.geometry = geometry,
	};

	const Lens lens = lensOf(file.shot.camera, file.shot.render);
	if (options.speed) {
		std::printf("rays per second at %dx%d: 1 thread %.0f, %d threads %.0f\n", lens.width, lens.height, raysPerSecond(geometry, lens, 1), options.threads, raysPerSecond(geometry, lens, options.threads));
	}
	if (options.traces > 0) {
		traceCheck(model, options.traces, options.threads);
	}
	if (!options.normals.empty()) {
		writeUngradedPpm(normalsImage(geometry, lens, options.threads), options.normals);
	}
	return 0;
}
