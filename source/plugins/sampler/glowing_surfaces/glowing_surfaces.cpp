#include "plugins/sampler/glowing_surfaces/glowing_surfaces.h"

#include "plugins/geometry/tree/boxes.h"
#include "plugins/geometry/tree/reach.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace kodanuki {

constexpr int finerLevels           = 2;
constexpr int deepestGrid           = 21;
constexpr std::uint64_t noGridPlace = ~std::uint64_t(0);

struct FoundCell {
	std::uint64_t place;
	double guess;
	double weight;
	math::Vector middle;
	math::Vector half;
};

struct GlowSources {
	std::vector<double> leaves;
	std::vector<double> objects;
};

struct GridGathering {
	const Geometry& geometry;
	const GlowSources& sources;
	int depth;
	std::vector<FoundCell>& found;
};

struct CellBox {
	math::Vector middle;
	math::Vector half;
};

struct BoxSpan {
	double enter;
	double leave;
};

GlowCells noGlowCells() {
	const Region none = {
		.lower = { 0, 0, 0 },
		.size  = { 0, 0, 0 },
	};

	return GlowCells {
		.region      = none,
		.depth       = 0,
		.places      = {},
		.middles     = {},
		.halves      = {},
		.guesses     = {},
		.running     = {},
		.ballCentres = {},
		.ballRadii   = {},
		.ballGuesses = {},
	};
}

static double meanGlow(const Colour& colour, double scale) {
	return std::max(channelMean(colour) * scale, 0.0);
}

static double materialGlow(const Looks& looks, std::uint32_t material) {
	const Material& worn = looks.materials[material];
	return worn.aimed ? meanGlow(worn.glow, double(worn.strength)) : 0;
}

static double sceneLeafGlow(const Looks& looks, const Leaf& leaf) {
	double worn  = materialGlow(looks, leaf.material);
	double added = 0;
	for (const std::uint32_t coat : leaf.coats) {
		const Coat& layer = looks.coats[coat];
		added += layer.effect == CoatEffect::Glow ? meanGlow(layer.colour, double(layer.amount)) : 0;
		worn = layer.effect == CoatEffect::Paint ? std::max(worn, materialGlow(looks, layer.material)) : worn;
	}
	return worn + added;
}

static double stepsGlow(const std::vector<Step>& steps, const std::vector<double>& leaves) {
	double brightest = 0;
	for (const Step& step : steps) {
		brightest = step.leaf == noLeaf ? brightest : std::max(brightest, leaves[step.leaf]);
	}
	return brightest;
}

static std::vector<double> programGlows(const std::vector<Program>& programs, const std::vector<double>& leaves) {
	std::vector<double> glows;
	for (const Program& program : programs) {
		glows.push_back(stepsGlow(program.steps, leaves));
	}
	return glows;
}

static GlowSources glowSources(const Geometry& geometry, const Looks& looks) {
	std::vector<double> leaves;
	for (const Leaf& leaf : geometry.scene.leaves) {
		leaves.push_back(sceneLeafGlow(looks, leaf));
	}
	return GlowSources {
		.leaves  = leaves,
		.objects = programGlows(geometry.scene.objectPrograms, leaves),
	};
}

static bool anyGlow(const GlowSources& sources) {
	return std::any_of(sources.leaves.begin(), sources.leaves.end(), [](double glow) {
		return glow > 0;
	});
}

static double sourcedGlow(const GlowSources& sources, const Sourced& sourced) {
	const double near = sourced.leaf == noLeaf ? 0 : sources.leaves[sourced.leaf];
	const bool seam   = sourced.other != noLeaf && sourced.share > 0;
	return seam ? std::max(near, sources.leaves[sourced.other]) : near;
}

static CellBox gridBox(const GlowCells& glows, const std::uint32_t* place) {
	const double cells        = std::ldexp(1.0, glows.depth);
	const Region& region      = glows.region;
	const math::Vector half   = { 0.5 * region.size[0] / cells, 0.5 * region.size[1] / cells, 0.5 * region.size[2] / cells };
	const math::Vector middle = { region.lower[0] + (2 * place[0] + 1) * half.x, region.lower[1] + (2 * place[1] + 1) * half.y, region.lower[2] + (2 * place[2] + 1) * half.z };

	return CellBox {
		.middle = middle,
		.half   = half,
	};
}

static std::uint64_t gridPlace(int depth, const std::uint32_t* place) {
	const std::uint64_t cells = std::uint64_t(1) << depth;
	return place[0] + cells * (place[1] + cells * std::uint64_t(place[2]));
}

static GlowCells gridOf(const Geometry& geometry, int depth) {
	GlowCells glows = noGlowCells();
	glows.region    = treeOf(geometry).region;
	glows.depth     = depth;
	return glows;
}

static math::Interval spanAround(double middle, double half) {
	return math::Interval {
		.lower = middle - half,
		.upper = middle + half,
	};
}

static Box gridCellBox(const CellBox& box) {
	return Box {
		.axes = { spanAround(box.middle.x, box.half.x), spanAround(box.middle.y, box.half.y), spanAround(box.middle.z, box.half.z) },
	};
}

static void keepGridCell(const GridGathering& gathering, const std::vector<std::uint32_t>& near, const std::uint32_t* place) {
	const CellBox box     = gridBox(gridOf(gathering.geometry, gathering.depth), place);
	const Sourced sourced = objectsSurface(gathering.geometry.scene, objectsMeeting(gathering.geometry, near, gridCellBox(box)), box.middle);
	const double guess    = sourcedGlow(gathering.sources, sourced);
	if (!(std::abs(sourced.value) <= math::length(box.half)) || !(guess > 0)) {
		return;
	}

	const FoundCell found = {
		.place  = gridPlace(gathering.depth, place),
		.guess  = guess,
		.weight = guess,
		.middle = box.middle,
		.half   = box.half,
	};

	gathering.found.push_back(found);
}

static double gridCellSide(const GridGathering& gathering, int axis) {
	return std::ldexp(treeOf(gathering.geometry).region.size[axis], -gathering.depth);
}

static std::uint32_t firstGridStep(const GridGathering& gathering, const Box& box, int axis) {
	const double side   = gridCellSide(gathering, axis);
	const double inside = box.axes[axis].lower + 0.5 * std::min(side, box.axes[axis].upper - box.axes[axis].lower);
	return std::uint32_t((inside - treeOf(gathering.geometry).region.lower[axis]) / side);
}

static void keepCoveredCells(const GridGathering& gathering, const std::vector<std::uint32_t>& near, const Box& box) {
	const std::uint32_t side     = std::uint32_t(std::max(1.0, std::round((box.axes[0].upper - box.axes[0].lower) / gridCellSide(gathering, 0))));
	const std::uint32_t first[3] = { firstGridStep(gathering, box, 0), firstGridStep(gathering, box, 1), firstGridStep(gathering, box, 2) };
	for (std::uint32_t k = 0; k < side * side * side; ++k) {
		const std::uint32_t place[3] = { first[0] + k % side, first[1] + k / side % side, first[2] + k / (side * side) };
		keepGridCell(gathering, near, place);
	}
}

static Box coveredHull(const GridGathering& gathering, const std::vector<Box>& boxes) {
	Box hull = nothingBox();
	for (const Box& box : boxes) {
		hull = boxHull(hull, box);
	}
	const double side[3] = { gridCellSide(gathering, 0), gridCellSide(gathering, 1), gridCellSide(gathering, 2) };
	for (int axis = 0; axis < 3 && !boxEmpty(hull); ++axis) {
		hull.axes[axis] = spanAround(0.5 * (hull.axes[axis].lower + hull.axes[axis].upper), 0.5 * (hull.axes[axis].upper - hull.axes[axis].lower) + side[axis]);
	}
	return hull;
}

static void gatherGridObject(const GridGathering& gathering, std::uint32_t object) {
	if (!(gathering.sources.objects[object] > 0)) {
		return;
	}
	const std::vector<Box> boxes          = fieldBoxes(gathering.geometry.scene.objectPrograms[object], treeOf(gathering.geometry).region, gathering.depth + finerLevels);
	const std::vector<std::uint32_t> near = objectsMeeting(gathering.geometry, everyObject(gathering.geometry.scene), coveredHull(gathering, boxes));
	std::uint64_t last                    = noGridPlace;
	for (const Box& box : boxes) {
		const std::uint32_t first[3] = { firstGridStep(gathering, box, 0), firstGridStep(gathering, box, 1), firstGridStep(gathering, box, 2) };
		if (gridPlace(gathering.depth, first) == last) {
			continue;
		}
		last = gridPlace(gathering.depth, first);
		keepCoveredCells(gathering, near, box);
	}
}

static std::vector<FoundCell> mergedCells(std::vector<FoundCell> found) {
	std::stable_sort(found.begin(), found.end(), [](const FoundCell& a, const FoundCell& b) {
		return a.place < b.place;
	});

	std::vector<FoundCell> merged;
	for (const FoundCell& cell : found) {
		if (merged.empty() || merged.back().place != cell.place) {
			merged.push_back(cell);
			continue;
		}
		merged.back().guess  = std::max(merged.back().guess, cell.guess);
		merged.back().weight = std::max(merged.back().weight, cell.weight);
	}
	return merged;
}

static GlowCells keptCells(const GlowCells& empty, const std::vector<FoundCell>& found) {
	GlowCells glows = empty;
	double total    = 0;
	for (const FoundCell& cell : mergedCells(found)) {
		total += cell.weight;
		glows.places.push_back(cell.place);
		glows.middles.push_back(cell.middle);
		glows.halves.push_back(cell.half);
		glows.guesses.push_back(cell.guess);
		glows.running.push_back(total);
	}
	return glows;
}

constexpr int ballLevels = 10;

static math::Vector boxesMiddle(const std::vector<Box>& boxes) {
	math::Vector lower = { 1e300, 1e300, 1e300 };
	math::Vector upper = { -1e300, -1e300, -1e300 };
	for (const Box& box : boxes) {
		lower = { std::min(lower.x, box.axes[0].lower), std::min(lower.y, box.axes[1].lower), std::min(lower.z, box.axes[2].lower) };
		upper = { std::max(upper.x, box.axes[0].upper), std::max(upper.y, box.axes[1].upper), std::max(upper.z, box.axes[2].upper) };
	}
	return (lower + upper) * 0.5;
}

static double boxesReach(const std::vector<Box>& boxes, const math::Vector& centre) {
	double radius = 0;
	for (const Box& box : boxes) {
		const math::Vector far = { std::max(std::abs(box.axes[0].lower - centre.x), std::abs(box.axes[0].upper - centre.x)), std::max(std::abs(box.axes[1].lower - centre.y), std::abs(box.axes[1].upper - centre.y)), std::max(std::abs(box.axes[2].lower - centre.z), std::abs(box.axes[2].upper - centre.z)) };
		radius                 = std::max(radius, math::length(far));
	}
	return radius;
}

GlowCells withGlowBalls(const Geometry& geometry, const Looks& looks, const GlowCells& cells) {
	const GlowSources sources = glowSources(geometry, looks);
	GlowCells glows           = cells;
	for (std::uint32_t object = 0; object < sources.objects.size(); ++object) {
		const std::vector<Box> boxes = sources.objects[object] > 0 ? fieldBoxes(geometry.scene.objectPrograms[object], treeOf(geometry).region, ballLevels + grownLevels(treeOf(geometry))) : std::vector<Box> {};
		if (boxes.empty()) {
			continue;
		}
		const math::Vector centre = boxesMiddle(boxes);
		glows.ballCentres.push_back(centre);
		glows.ballRadii.push_back(boxesReach(boxes, centre));
		glows.ballGuesses.push_back(sources.objects[object]);
	}
	return glows;
}

GlowCells gatheredGlowGrid(const Geometry& geometry, const Looks& looks, int levels) {
	const int depth           = std::min(levels + grownLevels(treeOf(geometry)), deepestGrid);
	const GlowSources sources = glowSources(geometry, looks);
	if (!anyGlow(sources)) {
		return noGlowCells();
	}
	std::vector<FoundCell> found;

	const GridGathering gathering = {
		.geometry = geometry,
		.sources  = sources,
		.depth    = depth,
		.found    = found,
	};

	for (std::uint32_t object = 0; object < sources.objects.size(); ++object) {
		gatherGridObject(gathering, object);
	}
	return keptCells(gridOf(geometry, depth), found);
}

static std::uint32_t placeIndex(const GlowCells& glows, std::uint64_t place) {
	const auto found = std::lower_bound(glows.places.begin(), glows.places.end(), place);
	return found != glows.places.end() && *found == place ? std::uint32_t(found - glows.places.begin()) : noCell;
}

static std::uint32_t gridCellAt(const GlowCells& glows, const math::Vector& point) {
	const double cells = std::ldexp(1.0, glows.depth);
	std::uint32_t place[3];
	for (int axis = 0; axis < 3; ++axis) {
		const double across = (math::component(point, axis) - glows.region.lower[axis]) / glows.region.size[axis] * cells;
		if (!(across >= 0) || !(across < cells)) {
			return noCell;
		}
		place[axis] = std::uint32_t(across);
	}
	return placeIndex(glows, gridPlace(glows.depth, place));
}

static std::uint32_t cellAt(const GlowCells& glows, const math::Vector& place) {
	return glows.places.empty() ? noCell : gridCellAt(glows, place);
}

static double coneFall(double radius, double distance) {
	const double sideways = radius / distance;
	return sideways * sideways / (1 + std::sqrt(std::max(1 - sideways * sideways, 0.0)));
}

static BoxSpan noSpan() {
	return BoxSpan {
		.enter = 0,
		.leave = -1,
	};
}

static BoxSpan cellSpan(const GlowCells& glows, std::uint32_t cell, const math::Vector& origin, const math::Vector& direction) {
	BoxSpan span = {
		.enter = -std::numeric_limits<double>::infinity(),
		.leave = std::numeric_limits<double>::infinity(),
	};

	for (int axis = 0; axis < 3; ++axis) {
		const double low     = math::component(glows.middles[cell] - glows.halves[cell], axis) - math::component(origin, axis);
		const double high    = math::component(glows.middles[cell] + glows.halves[cell], axis) - math::component(origin, axis);
		const double heading = math::component(direction, axis);
		if (heading == 0 && (low > 0 || high < 0)) {
			return noSpan();
		}
		if (heading == 0) {
			continue;
		}
		span.enter = std::max(span.enter, std::min(low / heading, high / heading));
		span.leave = std::min(span.leave, std::max(low / heading, high / heading));
	}
	return span;
}

static bool spanAhead(const BoxSpan& span) {
	return span.leave > std::max(span.enter, 0.0);
}

static double drawShare(const GlowCells& glows, std::uint32_t cell) {
	const double before = cell > 0 ? glows.running[cell - 1] : 0;
	return (glows.running[cell] - before) / glows.running.back();
}

static double cellDensity(const GlowCells& glows, std::uint32_t cell, const math::Vector& from, const math::Vector& toward) {
	const math::Vector offset = glows.middles[cell] - from;
	const double distance     = math::length(offset);
	const double radius       = math::length(glows.halves[cell]);
	if (distance <= radius) {
		return 0;
	}
	const double fall = coneFall(radius, distance);
	if (1 - math::dot(toward, offset) / distance > fall || !spanAhead(cellSpan(glows, cell, from, toward))) {
		return 0;
	}
	return drawShare(glows, cell) / (2 * math::pi * fall);
}

static std::uint32_t drawnCell(const GlowCells& glows, double part) {
	const double target    = part * glows.running.back();
	const std::size_t last = glows.running.size() - 1;
	const std::size_t cell = std::size_t(std::upper_bound(glows.running.begin(), glows.running.end(), target) - glows.running.begin());
	return std::uint32_t(std::min(cell, last));
}

static math::Vector inCone(const math::Vector& axis, double fall, const math::UnitPair& pair) {
	const double drop        = pair.u * fall;
	const double ring        = std::sqrt(std::max(drop * (2 - drop), 0.0));
	const double angle       = 2 * math::pi * pair.v;
	const math::Vector local = { ring * std::cos(angle), ring * std::sin(angle), 1 - drop };
	return math::normalized(math::toWorld(math::basisAround(axis), local));
}

static LightAim missedGlow() {
	return LightAim {
		.found    = false,
		.toward   = { 0, 0, 1 },
		.distance = 0,
		.radiance = flatSpectrum(0),
		.raw      = flatSpectrum(0),
		.density  = 0,
		.cell     = noCell,
	};
}

struct BallCone {
	double fall;
	double distance;
};

static BallCone ballCone(const GlowCells& glows, std::size_t ball, const math::Vector& from) {
	const double distance = math::length(glows.ballCentres[ball] - from);
	const double radius   = glows.ballRadii[ball];
	return BallCone {
		.fall     = distance > radius ? coneFall(radius, distance) : 0,
		.distance = distance,
	};
}

static double glowNear(const GlowCells& glows, const math::Vector& from) {
	double total = 0;
	for (std::size_t ball = 0; ball < glows.ballCentres.size(); ++ball) {
		total += glows.ballGuesses[ball] * 2 * math::pi * ballCone(glows, ball, from).fall;
	}
	return total;
}

static std::size_t ballHolding(const GlowCells& glows, const math::Vector& place) {
	for (std::size_t ball = 0; ball < glows.ballCentres.size(); ++ball) {
		if (math::length(place - glows.ballCentres[ball]) <= glows.ballRadii[ball]) {
			return ball;
		}
	}
	return glows.ballCentres.size();
}

static double ballDensity(const GlowCells& glows, std::size_t ball, const math::Vector& from) {
	if (ball >= glows.ballCentres.size() || !(ballCone(glows, ball, from).fall > 0)) {
		return 0;
	}
	const double near = glowNear(glows, from);
	return near > 0 ? glows.ballGuesses[ball] / near : 0;
}

static LightAim ballAim(const GlowCells& glows, const GlowDraw& draw) {
	const double near = glowNear(glows, draw.from);
	if (!(near > 0)) {
		return missedGlow();
	}
	const double target = draw.part * near;
	double running      = 0;
	std::size_t ball    = 0;
	for (std::size_t k = 0; k < glows.ballCentres.size(); ++k) {
		const double weight = glows.ballGuesses[k] * 2 * math::pi * ballCone(glows, k, draw.from).fall;
		if (weight > 0) {
			ball = k;
			running += weight;
			if (target < running) {
				break;
			}
		}
	}
	const BallCone cone       = ballCone(glows, ball, draw.from);
	const math::Vector offset = glows.ballCentres[ball] - draw.from;
	const math::Vector toward = inCone(offset / cone.distance, cone.fall, draw.pair);
	const double along        = math::dot(toward, offset);
	const double radius       = glows.ballRadii[ball];
	const double across       = along * along - (cone.distance * cone.distance - radius * radius);
	const double density      = glows.ballGuesses[ball] / near;
	if (!(cone.fall > 0) || !(across >= 0) || !(density > 0)) {
		return missedGlow();
	}
	return LightAim {
		.found    = true,
		.toward   = toward,
		.distance = along + std::sqrt(across),
		.radiance = flatSpectrum(glows.ballGuesses[ball] / density),
		.raw      = flatSpectrum(glows.ballGuesses[ball] / density),
		.density  = density,
		.cell     = std::uint32_t(glows.places.size() + ball),
	};
}

LightAim glowAim(const GlowCells& glows, const GlowDraw& draw) {
	if (!glows.ballCentres.empty()) {
		return ballAim(glows, draw);
	}
	const std::uint32_t cell  = drawnCell(glows, draw.part);
	const math::Vector offset = glows.middles[cell] - draw.from;
	const double distance     = math::length(offset);
	const double radius       = math::length(glows.halves[cell]);
	if (distance <= radius) {
		return missedGlow();
	}
	const double fall         = coneFall(radius, distance);
	const math::Vector toward = inCone(offset / distance, fall, draw.pair);
	const BoxSpan span        = cellSpan(glows, cell, draw.from, toward);
	const double density      = drawShare(glows, cell) / (2 * math::pi * fall);
	if (!spanAhead(span) || !(density > 0)) {
		return missedGlow();
	}
	return LightAim {
		.found    = true,
		.toward   = toward,
		.distance = span.leave,
		.radiance = flatSpectrum(glows.guesses[cell] / density),
		.raw      = flatSpectrum(glows.guesses[cell] / density),
		.density  = density,
		.cell     = cell,
	};
}

double glowDensity(const GlowCells& glows, const GlowSeen& seen) {
	if (!glows.ballCentres.empty()) {
		return ballDensity(glows, ballHolding(glows, seen.place), seen.from);
	}
	const std::uint32_t cell = cellAt(glows, seen.place);
	return cell == noCell ? 0 : cellDensity(glows, cell, seen.from, seen.toward);
}

GlowCount glowMixedCount(const GlowCells& glows, std::uint32_t cell, const GlowSeen& seen) {
	const std::size_t cells = glows.places.size();
	const bool in           = cell < cells ? cellAt(glows, seen.place) == cell : ballHolding(glows, seen.place) == cell - cells;
	return GlowCount {
		.in      = in,
		.guess   = cell < cells ? glows.guesses[cell] : glows.ballGuesses[cell - cells],
		.density = in ? glowDensity(glows, seen) : 0,
	};
}

double glowCounted(const GlowCells& glows, std::uint32_t cell, const math::Vector& place) {
	return cell != noCell && cellAt(glows, place) == cell ? 1 / glows.guesses[cell] : 0;
}

static std::shared_ptr<void> openedGlowCells() {
	return std::make_shared<GlowCells>(noGlowCells());
}

GlowCells& glowCellsState(States& states) {
	return *static_cast<GlowCells*>(heldState(states, "sampler/glowing_surfaces", openedGlowCells));
}

}
