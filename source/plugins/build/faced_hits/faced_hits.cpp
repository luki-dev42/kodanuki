#include "plugins/build/faced_hits/faced_hits.h"

#include "core/plugin.h"
#include "sdf/numbers.h"
#include "sdf/program.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace kodanuki {

const bool facedHitsBuilt = pluginBuilt("build/faced_hits");

constexpr std::uint32_t unknownOwner = 0xFu;

constexpr int mostDescriptions = 3;

constexpr std::size_t mostSplits = 2;

constexpr std::size_t mostPassWords = 7;

constexpr std::uint32_t noPaint = 0xFFFFFFu;

constexpr std::uint32_t paintOnly = 0x800000u;

constexpr double exactShare = 1e-3;

static bool blends(const Program& program) {
	for (const Step& step : program.steps) {
		if (step.opcode == Opcode::SmoothMinimum) {
			return true;
		}
	}
	return false;
}

constexpr std::uint32_t mixedLeaf = 0xFFFFFFFEu;
constexpr double sourceBand       = 1e-9;

struct SurfaceSample {
	bool found;
	double p[3];
	double gradient[3];
};

static SurfaceSample projectedOnto(const Program& program, const Box& box, const double* start) {
	thread_local std::vector<math::Dual> registers;
	SurfaceSample sample  = { .found = false, .p = { start[0], start[1], start[2] }, .gradient = { 0, 0, 0 } };
	const math::Dual zero = math::constantAs<math::Dual>(0);
	double size           = 0;
	for (int axis = 0; axis < 3; ++axis) {
		size = std::max(size, box.axes[axis].upper - box.axes[axis].lower);
	}
	for (int step = 0; step < 8; ++step) {
		const Inputs<math::Dual> inputs = {
			.arguments = nullptr,
			.p         = { math::coordinateAs<math::Dual>(sample.p[0], 0), math::coordinateAs<math::Dual>(sample.p[1], 1), math::coordinateAs<math::Dual>(sample.p[2], 2) },
			.n         = { zero, zero, zero },
		};
		const math::Dual f = evaluate(program, inputs, registers);
		const double g2    = f.gradient[0] * f.gradient[0] + f.gradient[1] * f.gradient[1] + f.gradient[2] * f.gradient[2];
		if (!(g2 > 0)) {
			return sample;
		}
		for (int axis = 0; axis < 3; ++axis) {
			sample.p[axis] -= f.value * f.gradient[axis] / g2;
			sample.gradient[axis] = f.gradient[axis] / std::sqrt(g2);
		}
		if (std::abs(f.value) / std::sqrt(g2) < 1e-9 * size) {
			break;
		}
	}
	sample.found = true;
	for (int axis = 0; axis < 3; ++axis) {
		sample.found = sample.found && sample.p[axis] >= box.axes[axis].lower && sample.p[axis] <= box.axes[axis].upper;
	}
	return sample;
}

static std::uint32_t tracedLeaf(const Program& program, const std::vector<double>& values, double band) {
	std::uint32_t at = program.result;
	for (;;) {
		const Step& step = program.steps[at];
		switch (step.opcode) {
			case Opcode::Negate: at = step.a; continue;
			case Opcode::Select: at = values[step.a] != 0 ? step.b : step.c; continue;
			case Opcode::Minimum:
			case Opcode::Maximum: {
				const double a = values[step.a];
				const double b = values[step.b];
				if (std::abs(a - b) <= band) {
					return mixedLeaf;
				}
				at = (step.opcode == Opcode::Minimum) == (a <= b) ? step.a : step.b;
				continue;
			}
			case Opcode::SmoothMinimum: {
				const double a = values[step.a];
				const double b = values[step.b];
				if (std::abs(a - b) <= std::max(band, values[step.c])) {
					return mixedLeaf;
				}
				at = a <= b ? step.a : step.b;
				continue;
			}
			default: return step.leaf;
		}
	}
}

struct SourceReading {
	std::uint32_t leaf;
	double value;
};

static SourceReading sourceAt(const RunQuery& query, const double* p, bool settled) {
	thread_local std::vector<double> registers;
	const double band       = settled ? -1.0 : sourceBand * (1 + std::max({ std::abs(p[0]), std::abs(p[1]), std::abs(p[2]) }));
	const Inputs<double> in = {
		.arguments = nullptr,
		.p         = { p[0], p[1], p[2] },
		.n         = { 0, 0, 0 },
	};
	double least       = std::numeric_limits<double>::infinity();
	std::uint32_t leaf = noLeaf;
	for (const std::shared_ptr<const Program>& program : query.programs) {
		const double value = evaluate(*program, in, registers);
		if (std::abs(value - least) <= band) {
			return SourceReading { .leaf = mixedLeaf, .value = value };
		}
		if (value < least) {
			least = value;
			leaf  = tracedLeaf(*program, registers, band);
		}
	}
	return SourceReading { .leaf = leaf, .value = least };
}

struct LeafSamples {
	std::uint32_t leaf;
	int found;
	bool mixed;
};

static void sampledFrom(const RunQuery& query, const Face& face, const double* start, LeafSamples& samples) {
	const SurfaceSample sample = projectedOnto(face.program, query.box, start);
	if (!sample.found || samples.mixed) {
		return;
	}
	const SourceReading reading = sourceAt(query, sample.p, false);
	const double size           = query.box.axes[0].upper - query.box.axes[0].lower;
	if (std::abs(reading.value) > 1e-7 * size) {
		return;
	}
	if (reading.leaf == mixedLeaf) {
		const double outside[3] = { sample.p[0] + 1e-5 * size * sample.gradient[0], sample.p[1] + 1e-5 * size * sample.gradient[1], sample.p[2] + 1e-5 * size * sample.gradient[2] };
		const double inward[3]  = { sample.p[0] - 1e-5 * size * sample.gradient[0], sample.p[1] - 1e-5 * size * sample.gradient[1], sample.p[2] - 1e-5 * size * sample.gradient[2] };
		if (sourceAt(query, outside, false).value < 0 && sourceAt(query, inward, false).value < 0) {
			return;
		}
	}
	if (reading.leaf == mixedLeaf || reading.leaf == noLeaf || (samples.found > 0 && reading.leaf != samples.leaf)) {
		samples.mixed = true;
		return;
	}
	samples.leaf = reading.leaf;
	samples.found += 1;
}

static std::uint32_t sampledLeaf(const RunQuery& query, const Face& face) {
	const Box& box           = query.box;
	LeafSamples samples      = { .leaf = noLeaf, .found = 0, .mixed = false };
	constexpr int corners[5] = { 8, 0, 3, 5, 6 };
	for (const int k : corners) {
		double start[3];
		for (int axis = 0; axis < 3; ++axis) {
			const double centre = 0.5 * (box.axes[axis].lower + box.axes[axis].upper);
			const double half   = 0.5 * (box.axes[axis].upper - box.axes[axis].lower);
			start[axis]         = k == 8 ? centre : centre + (((k >> axis) & 1) != 0 ? 0.5 : -0.5) * half;
		}
		sampledFrom(query, face, start, samples);
	}
	for (int k = 0; k < 27 && samples.found == 0 && !samples.mixed; ++k) {
		double start[3];
		int rest = k;
		for (int axis = 0; axis < 3; ++axis) {
			start[axis] = box.axes[axis].lower + (1.0 + 2.0 * (rest % 3)) / 6.0 * (box.axes[axis].upper - box.axes[axis].lower);
			rest /= 3;
		}
		sampledFrom(query, face, start, samples);
	}
	return samples.mixed || samples.found == 0 ? noLeaf : samples.leaf;
}

static void tallied(std::vector<std::pair<std::uint32_t, int>>& tally, std::uint32_t leaf) {
	auto at = std::find_if(tally.begin(), tally.end(), [&](const auto& t) {
		return t.first == leaf;
	});
	if (at != tally.end()) {
		at->second += 1;
		return;
	}
	tally.emplace_back(leaf, 1);
}

static std::array<double, 3> gridStart(const Box& box, int k) {
	std::array<double, 3> start = {};
	int rest                    = k;
	for (int axis = 0; axis < 3; ++axis) {
		start[std::size_t(axis)] = box.axes[axis].lower + (1.0 + 2.0 * (rest % 3)) / 6.0 * (box.axes[axis].upper - box.axes[axis].lower);
		rest /= 3;
	}
	return start;
}

static void talliedPieces(const RunQuery& query, const double* p, double band, std::uint32_t owner, std::vector<std::pair<std::uint32_t, int>>& tally) {
	thread_local std::vector<double> registers;
	const Inputs<double> in = {
		.arguments = nullptr,
		.p         = { p[0], p[1], p[2] },
		.n         = { 0, 0, 0 },
	};
	for (std::uint32_t k = 0; k < query.programs.size(); ++k) {
		if (owner < query.programs.size() && k != owner) {
			continue;
		}
		const double value       = evaluate(*query.programs[k], in, registers);
		const std::uint32_t leaf = std::abs(value) <= band ? tracedLeaf(*query.programs[k], registers, -1.0) : noLeaf;
		if (leaf != noLeaf && leaf != mixedLeaf) {
			tallied(tally, leaf);
		}
	}
}

static void talliedNear(const RunQuery& query, const double* p, std::uint32_t owner, std::vector<std::pair<std::uint32_t, int>>& tally) {
	const double size = query.box.axes[0].upper - query.box.axes[0].lower;
	if (owner < query.programs.size()) {
		talliedPieces(query, p, 0.05 * size, owner, tally);
		return;
	}
	const SourceReading reading = sourceAt(query, p, true);
	if (reading.leaf != noLeaf && reading.leaf != mixedLeaf && std::abs(reading.value) <= 0.05 * size) {
		tallied(tally, reading.leaf);
	}
}

static bool flatFace(const Face& face) {
	const double* q = face.quadric.coefficients;
	return face.proven && face.bound == 0 && q[0] == 0 && q[1] == 0 && q[2] == 0 && q[3] == 0 && q[4] == 0 && q[5] == 0;
}

static bool insideBox(const Box& box, const std::array<double, 3>& p) {
	bool inside = true;
	for (int axis = 0; axis < 3; ++axis) {
		inside = inside && p[std::size_t(axis)] >= box.axes[axis].lower && p[std::size_t(axis)] <= box.axes[axis].upper;
	}
	return inside;
}

static std::array<double, 3> onPlane(const SurfaceSample& plane, const std::array<double, 3>& start) {
	const double along = (start[0] - plane.p[0]) * plane.gradient[0] + (start[1] - plane.p[1]) * plane.gradient[1] + (start[2] - plane.p[2]) * plane.gradient[2];
	return { start[0] - along * plane.gradient[0], start[1] - along * plane.gradient[1], start[2] - along * plane.gradient[2] };
}

static void addedPoint(std::vector<std::array<double, 3>>& points, const std::array<double, 3>& p) {
	if (std::find(points.begin(), points.end(), p) == points.end()) {
		points.push_back(p);
	}
}

static std::vector<std::array<double, 3>> facePoints(const RunQuery& query, const Face& face) {
	std::vector<std::array<double, 3>> points;
	const std::array<double, 3> centre = gridStart(query.box, 13);
	const SurfaceSample plane          = flatFace(face) ? projectedOnto(face.program, query.box, centre.data()) : SurfaceSample { .found = false, .p = {}, .gradient = {} };
	const bool flat                    = plane.gradient[0] != 0 || plane.gradient[1] != 0 || plane.gradient[2] != 0;
	for (int k = 0; k < 27; ++k) {
		const std::array<double, 3> start = gridStart(query.box, k);
		const SurfaceSample sample        = flat ? plane : projectedOnto(face.program, query.box, start.data());
		const std::array<double, 3> p     = flat ? onPlane(plane, start) : std::array<double, 3> { sample.p[0], sample.p[1], sample.p[2] };
		if ((flat || sample.found) && insideBox(query.box, p)) {
			addedPoint(points, p);
		}
	}
	return points;
}

static std::vector<std::pair<std::uint32_t, int>> leafTally(const RunQuery& query, const std::vector<std::array<double, 3>>& points, std::uint32_t owner, bool near) {
	const double band = 1e-7 * (query.box.axes[0].upper - query.box.axes[0].lower);
	std::vector<std::pair<std::uint32_t, int>> tally;
	for (const std::array<double, 3>& p : points) {
		if (near) {
			talliedNear(query, p.data(), owner, tally);
			continue;
		}
		talliedPieces(query, p.data(), band, owner, tally);
	}
	return tally;
}

static std::uint32_t unseenLeaf(const RunQuery& query, const Face& face, const std::vector<std::array<double, 3>>& points) {
	std::vector<std::pair<std::uint32_t, int>> tally = leafTally(query, points, face.owner, false);
	tally                                            = tally.empty() ? leafTally(query, points, face.owner, true) : tally;
	auto most                                        = std::max_element(tally.begin(), tally.end(), [](const auto& a, const auto& b) {
		return a.second < b.second;
	});
	return most == tally.end() ? noLeaf : most->first;
}

static bool sameSurface(const Face& a, const Face& b) {
	double largestA = 0;
	double largestB = 0;
	for (int k = 0; k < 10; ++k) {
		largestA = std::max(largestA, std::abs(a.quadric.coefficients[k]));
		largestB = std::max(largestB, std::abs(b.quadric.coefficients[k]));
	}
	if (!(largestA > 0 && largestB > 0)) {
		return false;
	}
	bool same     = true;
	bool opposite = true;
	for (int k = 0; k < 10; ++k) {
		const double x = a.quadric.coefficients[k] / largestA;
		const double y = b.quadric.coefficients[k] / largestB;
		same           = same && std::abs(x - y) <= 1e-6;
		opposite       = opposite && std::abs(x + y) <= 1e-6;
	}
	return same || opposite;
}

static bool duplicated(const std::vector<Face>& faces, std::uint32_t j) {
	for (std::uint32_t k = 0; k < faces.size(); ++k) {
		if (k != j && sameSurface(faces[j], faces[k])) {
			return true;
		}
	}
	return false;
}

static std::uint32_t onePaint(const RunQuery& query) {
	std::uint32_t leaf = noLeaf;
	for (const std::shared_ptr<const Program>& program : query.programs) {
		for (const Step& step : program->steps) {
			if (step.leaf != noLeaf && leaf != noLeaf && step.leaf != leaf) {
				return noLeaf;
			}
			leaf = step.leaf != noLeaf ? step.leaf : leaf;
		}
	}
	return leaf;
}

static bool namesLeaf(const Program& program, std::uint32_t leaf) {
	return std::any_of(program.steps.begin(), program.steps.end(), [&](const Step& step) {
		return step.leaf == leaf;
	});
}

static std::uint32_t paintOf(const RunQuery& query, std::uint32_t leaf) {
	for (std::uint32_t k = 0; k < query.programs.size() && leaf != noLeaf; ++k) {
		if (!namesLeaf(*query.programs[k], leaf)) {
			continue;
		}
		const std::uint32_t offset = leaf - slotLeastLeaf(query.slots, query.objects[k]);
		return k < 0x7Fu && offset < 0xFFFFu ? k << 16 | offset : noPaint;
	}
	return noPaint;
}

static std::uint32_t describedWord(std::uint32_t exact, std::uint32_t paint) {
	return (exact & 0xFFu) | paint << 8;
}

static std::uint32_t describedExact(std::uint32_t word) {
	return word & 0xFFu;
}

static std::uint32_t describedPaint(std::uint32_t word) {
	return word >> 8;
}

static std::uint32_t ownersWord(const std::vector<Face>& faces) {
	std::uint32_t owners = 0xFFFFFFFFu;
	for (std::size_t j = 0; j < faces.size(); ++j) {
		const std::uint32_t owner = faces[j].owner < unknownOwner ? faces[j].owner : unknownOwner;
		owners                    = (owners & ~(unknownOwner << (4 * j))) | (owner << (4 * j));
	}
	return owners;
}

static std::uint32_t lastLeaf(const RunQuery& query, std::uint32_t k) {
	if (query.slots.empty()) {
		return noLeaf;
	}
	const ObjectSlot& object = query.slots[query.objects[k]];
	if (!object.program) {
		return object.leaves;
	}
	std::uint32_t most = object.leaves;
	for (const Step& step : object.program->steps) {
		most = step.leaf != noLeaf && step.leaf > most ? step.leaf : most;
	}
	return most;
}

static std::uint32_t shownLeaf(const RunQuery& query, const Face& face, std::uint32_t leaf) {
	return leaf == lastLeaf(query, face.owner < query.programs.size() ? face.owner : 0) ? noLeaf : leaf;
}

static void described(std::uint32_t own, std::uint32_t j, std::uint32_t* leaves, std::uint32_t* masks) {
	int slot = -1;
	for (int k = mostDescriptions - 1; k >= 0 && own != noPaint; --k) {
		slot = leaves[k] == noPaint || leaves[k] == own ? k : slot;
	}
	if (slot >= 0) {
		leaves[slot] = own;
		masks[slot] |= 1u << j;
	}
}

static bool exactFace(const Face& face, double tolerance) {
	const bool proven = face.proven ? face.bound <= exactShare * tolerance * face.scale : face.ring.has_value();
	return proven && !face.shared && !blends(face.program);
}

static std::array<double, 3> sidePoint(const Box& box, int side, int k) {
	const int axis          = side / 2;
	const int across        = (axis + 1) % 3;
	const int along         = (axis + 2) % 3;
	std::array<double, 3> p = {};
	p[std::size_t(axis)]    = (side & 1) != 0 ? box.axes[axis].upper : box.axes[axis].lower;
	p[std::size_t(across)]  = box.axes[across].lower + (1.0 + 2.0 * (k % 3)) / 6.0 * (box.axes[across].upper - box.axes[across].lower);
	p[std::size_t(along)]   = box.axes[along].lower + (1.0 + 2.0 * (k / 3)) / 6.0 * (box.axes[along].upper - box.axes[along].lower);
	return p;
}

static std::uint32_t sideLeaf(const RunQuery& query, int side) {
	const double size                  = query.box.axes[0].upper - query.box.axes[0].lower;
	const std::array<double, 3> centre = sidePoint(query.box, side, 4);
	if (std::abs(sourceAt(query, centre.data(), true).value) > 0.76 * size) {
		return noLeaf;
	}
	std::vector<std::pair<std::uint32_t, int>> tally;
	for (int k = 0; k < 9; ++k) {
		const std::array<double, 3> p = sidePoint(query.box, side, k);
		const SourceReading reading   = sourceAt(query, p.data(), true);
		if (reading.leaf != noLeaf && reading.leaf != mixedLeaf && std::abs(reading.value) <= 0.05 * size) {
			tallied(tally, reading.leaf);
		}
	}
	auto most = std::max_element(tally.begin(), tally.end(), [](const auto& a, const auto& b) {
		return a.second < b.second;
	});
	return most == tally.end() ? noLeaf : most->first;
}

static std::uint32_t sideWord(std::uint32_t paint, std::uint32_t mask) {
	return mask != 0 ? (paint & 0xFFFFFFu) | mask << 24 : 0xFFFFFFFFu;
}

std::array<std::uint32_t, 2> solidSides(const RunQuery& query) {
	if (!facedHitsBuilt || !query.paintWords) {
		return { 0xFFFFFFFFu, 0xFFFFFFFFu };
	}
	std::uint32_t paints[mostDescriptions] = { noPaint, noPaint, noPaint };
	std::uint32_t masks[mostDescriptions]  = { 0, 0, 0 };
	for (int side = 0; side < 6; ++side) {
		described(paintOf(query, sideLeaf(query, side)), std::uint32_t(side), paints, masks);
	}
	const int last  = std::popcount(masks[2]) > std::popcount(masks[1]) ? 2 : 1;
	const int first = std::popcount(masks[last]) > std::popcount(masks[0]) ? last : 0;
	const int other = first == 0 ? last : 0;
	return { sideWord(paints[first], masks[first]), sideWord(paints[other], masks[other]) };
}

struct FaceSplit {
	std::uint32_t face;
	std::uint32_t other;
	std::uint32_t below;
	std::uint32_t above;
};

struct SplitSample {
	std::array<double, 3> p;
	std::uint32_t signs;
	std::uint32_t leaf;
};

static std::vector<SplitSample> splitSamples(const RunQuery& query, const std::vector<std::array<double, 3>>& points) {
	const double band = 1e-7 * (query.box.axes[0].upper - query.box.axes[0].lower);
	std::vector<SplitSample> samples;
	for (const std::array<double, 3>& p : points) {
		const SourceReading reading = sourceAt(query, p.data(), true);
		if (std::abs(reading.value) <= band && reading.leaf != mixedLeaf && reading.leaf != noLeaf) {
			samples.push_back(SplitSample { .p = p, .signs = 0, .leaf = reading.leaf });
		}
	}
	return samples;
}

static void signedSamples(const RunQuery& query, std::vector<SplitSample>& samples) {
	thread_local std::vector<double> registers;
	for (SplitSample& sample : samples) {
		const Inputs<double> in = {
			.arguments = nullptr,
			.p         = { sample.p[0], sample.p[1], sample.p[2] },
			.n         = { 0, 0, 0 },
		};
		for (std::size_t k = 0; k < query.faces.faces.size(); ++k) {
			sample.signs |= evaluate(query.faces.faces[k].program, in, registers) < 0 ? 1u << k : 0u;
		}
	}
}

struct LeafCount {
	std::uint32_t leaf;
	int count;
};

static LeafCount mostOf(const std::vector<std::pair<std::uint32_t, int>>& tally) {
	auto most = std::max_element(tally.begin(), tally.end(), [](const auto& a, const auto& b) {
		return a.second < b.second;
	});
	return most == tally.end() ? LeafCount { .leaf = noLeaf, .count = 0 } : LeafCount { .leaf = most->first, .count = most->second };
}

static LeafCount sideMost(const std::vector<SplitSample>& samples, std::uint32_t other, std::uint32_t side) {
	std::vector<std::pair<std::uint32_t, int>> tally;
	for (const SplitSample& sample : samples) {
		if (((sample.signs >> other) & 1u) == side) {
			tallied(tally, sample.leaf);
		}
	}
	return mostOf(tally);
}

static std::vector<std::pair<std::uint32_t, int>> sampleTally(const std::vector<SplitSample>& samples) {
	std::vector<std::pair<std::uint32_t, int>> tally;
	for (const SplitSample& sample : samples) {
		tallied(tally, sample.leaf);
	}
	return tally;
}

static std::optional<FaceSplit> faceSplit(const RunQuery& query, std::vector<SplitSample> samples, std::uint32_t face) {
	const std::uint32_t faces = std::uint32_t(query.faces.faces.size());
	int best                  = mostOf(sampleTally(samples)).count;
	if (best == int(samples.size())) {
		return std::nullopt;
	}
	signedSamples(query, samples);
	std::optional<FaceSplit> found;
	for (std::uint32_t other = 0; other < faces; ++other) {
		const LeafCount below = sideMost(samples, other, 0);
		const LeafCount above = sideMost(samples, other, 1);
		const bool better     = other != face && below.leaf != above.leaf && below.count > 0 && above.count > 0 && below.count + above.count > best;
		best                  = better ? below.count + above.count : best;
		found                 = better ? std::optional<FaceSplit>(FaceSplit { .face = face, .other = other, .below = below.leaf, .above = above.leaf }) : found;
	}
	return found;
}

static std::uint32_t paintWordAt(const std::vector<std::uint32_t>& words, std::uint32_t face, std::uint32_t paint) {
	for (std::uint32_t k = 1; k < words.size(); ++k) {
		if (((describedExact(words[k]) >> face) & 1u) != 0 && (describedPaint(words[k]) & ~paintOnly) == paint) {
			return k;
		}
	}
	return 0;
}

static std::uint32_t splitWord(const std::vector<std::uint32_t>& words, const std::vector<FaceSplit>& splits, const RunQuery& query) {
	std::uint32_t word = 0;
	for (std::size_t k = 0; k < splits.size() && k < mostSplits; ++k) {
		const std::uint32_t at = paintWordAt(words, splits[k].face, paintOf(query, splits[k].above));
		word |= at != 0 ? (splits[k].face | splits[k].other << 3 | at << 6 | 1u << 9) << (8 + 10 * k) : 0u;
	}
	return word;
}

std::vector<std::uint32_t> facedWords(const RunQuery& query) {
	if (!facedHitsBuilt) {
		return {};
	}
	const std::vector<Face>& faces         = query.faces.faces;
	const std::uint32_t painted            = onePaint(query);
	std::uint32_t leaves[mostDescriptions] = { noPaint, noPaint, noPaint };
	std::uint32_t exact[mostDescriptions]  = { 0, 0, 0 };
	std::uint32_t shown[mostDescriptions]  = { noPaint, noPaint, noPaint };
	std::uint32_t paints[mostDescriptions] = { 0, 0, 0 };
	std::vector<FaceSplit> splits;
	for (std::uint32_t j = 0; j < faces.size(); ++j) {
		if (duplicated(faces, j)) {
			continue;
		}
		const std::uint32_t paint = exactFace(faces[j], query.tolerance) ? paintOf(query, painted != noLeaf ? painted : sampledLeaf(query, faces[j])) : noPaint;
		if (paint != noPaint) {
			described(paint, j, leaves, exact);
			continue;
		}
		if (!query.paintWords) {
			continue;
		}
		const std::vector<std::array<double, 3>> points = painted == noLeaf ? facePoints(query, faces[j]) : std::vector<std::array<double, 3>> {};
		const std::vector<SplitSample> samples          = splitSamples(query, points);
		const std::optional<FaceSplit> split            = splits.size() < mostSplits ? faceSplit(query, samples, j) : std::nullopt;
		if (split) {
			described(paintOf(query, split->below), j, shown, paints);
			described(paintOf(query, split->above), j, shown, paints);
			splits.push_back(*split);
			continue;
		}
		const std::uint32_t leaf = painted != noLeaf ? painted : (samples.empty() ? unseenLeaf(query, faces[j], points) : mostOf(sampleTally(samples)).leaf);
		described(paintOf(query, shownLeaf(query, faces[j], leaf)), j, shown, paints);
	}
	const std::uint32_t owners       = ownersWord(faces);
	std::vector<std::uint32_t> words = { owners };
	for (int k = 0; k < mostDescriptions && exact[k] != 0; ++k) {
		words.push_back(describedWord(exact[k], leaves[k]));
	}
	for (int k = 0; k < mostDescriptions && paints[k] != 0; ++k) {
		words.push_back(describedWord(paints[k], shown[k] | paintOnly));
	}
	const std::uint32_t split = splitWord(words, splits, query);
	if (split != 0 && words.size() < mostPassWords) {
		words.push_back(split);
	}
	if (words.size() == 1 && owners == 0xFFFFFFFFu) {
		return {};
	}
	return words;
}

static std::uint32_t keptBits(std::uint32_t mask, std::uint32_t kept) {
	std::uint32_t packed = 0;
	int next             = 0;
	for (std::uint32_t rest = kept; rest != 0; rest &= rest - 1) {
		packed |= ((mask >> std::countr_zero(rest)) & 1u) << next;
		next += 1;
	}
	return packed;
}

static std::uint32_t keptOwners(std::uint32_t owners, std::uint32_t kept) {
	std::uint32_t packed = 0xFFFFFFFFu;
	int next             = 0;
	for (std::uint32_t rest = kept; rest != 0; rest &= rest - 1) {
		const std::uint32_t owner = (owners >> (4 * std::countr_zero(rest))) & unknownOwner;
		packed                    = (packed & ~(unknownOwner << (4 * next))) | (owner << (4 * next));
		next += 1;
	}
	return packed;
}

static std::uint32_t keptFace(std::uint32_t face, std::uint32_t kept) {
	return ((kept >> face) & 1u) != 0 ? std::uint32_t(std::popcount(kept & ((1u << face) - 1u))) : 8u;
}

static std::uint32_t keptSplits(std::uint32_t word, std::uint32_t kept) {
	std::uint32_t folded = 0;
	for (std::size_t k = 0; k < mostSplits; ++k) {
		const std::uint32_t slot  = (word >> (8 + 10 * k)) & 0x3FFu;
		const std::uint32_t face  = keptFace(slot & 7u, kept);
		const std::uint32_t other = keptFace((slot >> 3) & 7u, kept);
		const bool held           = (slot >> 9) != 0 && face < 8 && other < 8;
		folded |= held ? (face | other << 3 | (slot & 0x3C0u)) << (8 + 10 * k) : 0u;
	}
	return folded;
}

static std::uint32_t foldedWord(std::uint32_t word, std::uint32_t kept) {
	if (describedExact(word) == 0) {
		return keptSplits(word, kept);
	}
	const std::uint32_t mask = keptBits(describedExact(word), kept);
	return mask != 0 ? describedWord(mask, describedPaint(word)) : 0u;
}

std::vector<std::uint32_t> foldedFacedWords(const std::uint32_t* words, std::uint32_t count, std::uint32_t kept) {
	if (count == 0) {
		return {};
	}
	std::vector<std::uint32_t> folded = { keptOwners(words[0], kept) };
	for (std::uint32_t k = 1; k < count; ++k) {
		folded.push_back(foldedWord(words[k], kept));
	}
	return folded;
}

FacedFace facedFace(const std::uint32_t* run, std::uint32_t face) {
	const RunHeader header  = runHeader(run[0]);
	const std::uint32_t* at = run + 1 + tableWordCount(header.count);

	FacedFace known = {
		.exact   = false,
		.leaf    = noLeaf,
		.painter = 0,
		.owner   = unknownOwner,
	};

	if (header.passWords == 0 || face >= 8) {
		return known;
	}
	known.owner = (at[0] >> (4 * face)) & unknownOwner;
	for (std::uint32_t k = 1; k < header.passWords; ++k) {
		if (((describedExact(at[k]) >> face) & 1u) != 0 && (describedPaint(at[k]) & paintOnly) == 0) {
			known.exact   = true;
			known.leaf    = describedPaint(at[k]) & 0xFFFFu;
			known.painter = describedPaint(at[k]) >> 16;
		}
	}
	return known;
}

static bool runTableBit(const std::uint32_t* run, std::uint32_t count, std::uint32_t bits) {
	return count == 1 ? bits == 1 : ((run[1 + bits / 32] >> (bits % 32)) & 1u) != 0;
}

bool facedBorder(const std::uint32_t* run, std::uint32_t face, std::uint32_t bits) {
	const RunHeader header    = runHeader(run[0]);
	const std::uint32_t words = tableWordCount(header.count);
	const std::uint32_t owner = facedFace(run, face).owner;
	if (owner == unknownOwner) {
		return true;
	}
	std::uint32_t own = 0;
	for (std::uint32_t k = 0; k < header.count; ++k) {
		own |= facedFace(run, k).owner == owner ? 1u << k : 0u;
	}
	std::uint32_t outside = 0;
	for (std::uint32_t w = words; w > 0; --w) {
		const std::uint32_t zeros = ~run[w] & (header.count < 5 ? (1u << (1u << header.count)) - 1u : 0xFFFFFFFFu);
		outside                   = zeros != 0 ? (w - 1) * 32 + std::uint32_t(std::countr_zero(zeros)) : outside;
	}
	const std::uint32_t at = (bits & own) | (outside & ~own);
	return runTableBit(run, header.count, at) != runTableBit(run, header.count, at ^ (1u << face));
}

static const float* faceWords(const std::uint32_t* run, std::uint32_t face) {
	const RunHeader header = runHeader(run[0]);
	std::uint32_t at       = firstFaceWord(header);
	for (std::uint32_t k = 0; k < face; ++k) {
		at += faceWordCount(header, k, run + at);
	}
	return reinterpret_cast<const float*>(run + at);
}

static std::array<float, 3> ringGradient(const float* ring, const float* u) {
	float v[3];
	for (int k = 0; k < 3; ++k) {
		v[k] = ring[k] + ring[3 + k] * u[0] + ring[6 + k] * u[1] + ring[9 + k] * u[2];
	}
	const float major             = ring[12];
	const float minor             = ring[13];
	const float q                 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + major * major - minor * minor;
	const float m                 = 8.0f * major * major;
	const float dv[3]             = { 4.0f * q * v[0] - m * v[0], 4.0f * q * v[1] - m * v[1], 4.0f * q * v[2] };
	const float sign              = minor < 0.0f ? -1.0f : 1.0f;
	std::array<float, 3> gradient = { 0, 0, 0 };
	for (int j = 0; j < 3; ++j) {
		gradient[std::size_t(j)] = sign * (dv[0] * ring[3 + 3 * j] + dv[1] * ring[4 + 3 * j] + dv[2] * ring[5 + 3 * j]);
	}
	return gradient;
}

std::array<float, 3> facedGradient(const std::uint32_t* run, std::uint32_t face, const float* unit) {
	const float* f = faceWords(run, face);
	const float* u = unit;
	switch (faceKind(runHeader(run[0]), face)) {
		case FaceKind::Plane: return { f[0], f[1], f[2] };
		case FaceKind::Quadric: return { 2.0f * f[0] * u[0] + f[3] * u[1] + f[4] * u[2] + f[6], 2.0f * f[1] * u[1] + f[3] * u[0] + f[5] * u[2] + f[7], 2.0f * f[2] * u[2] + f[4] * u[0] + f[5] * u[1] + f[8] };
		case FaceKind::Ring: return ringGradient(f, u);
		case FaceKind::Patch: break;
	}
	return { 0, 0, 0 };
}

}
