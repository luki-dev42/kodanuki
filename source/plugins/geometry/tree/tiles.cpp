#include "plugins/geometry/tree/tiles.h"
#include "plugins/geometry/tree/boxes.h"
#include "plugins/geometry/tree/lazy.h"
#include "sdf/compare.h"
#include "shared/parallel.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace kodanuki {

struct RanTile {
	TileContent content;
	std::vector<std::uint64_t> keys;
	std::vector<Box> boxes;
	int level;
	double seconds;
};

struct TileRange {
	std::int64_t lowest[3];
	std::int64_t highest[3];
};

struct KeyedObject {
	std::uint64_t key;
	std::uint32_t object;
};

static std::string leastText(double least) {
	char text[32];
	std::snprintf(text, sizeof(text), "%g", least);
	return text;
}

static std::string blockText(const TileBlock& block) {
	const Location& location = tileBlockLocation(block);
	return *location.file + ":" + std::to_string(location.line) + ":" + std::to_string(location.column) + ": ";
}

static std::string narrowStep(const TileSource& source) {
	for (const TileBlock& block : source.scene.tiles) {
		if (std::min({ block.step[0], block.step[1], block.step[2] }) >= leastTileSteps * source.least) {
			continue;
		}
		return blockText(block) + "a tile's step is at least 16 times the least tolerance, " + leastText(source.least) + " m";
	}
	return {};
}

static bool refusedSteps(const TileSource& source) {
	const std::string error = narrowStep(source);
	if (error.empty()) {
		return false;
	}
	std::fprintf(stderr, "%s\n", error.c_str());
	if (!source.forgiving) {
		std::exit(1);
	}
	return true;
}

static std::array<std::int64_t, 6> blockBounds(const TileBlock& block) {
	return { block.from[0], block.from[1], block.from[2], block.to[0], block.to[1], block.to[2] };
}

HeldTiles noTiles(const TileSource& source) {
	std::vector<std::array<double, 3>> steps;
	std::vector<std::array<std::int64_t, 6>> bounds;
	for (const TileBlock& block : source.scene.tiles) {
		steps.push_back({ block.step[0], block.step[1], block.step[2] });
		bounds.push_back(blockBounds(block));
	}
	return HeldTiles {
		.tiles       = {},
		.numbers     = {},
		.freeNumbers = {},
		.freeSlots   = {},
		.retired     = {},
		.readNames   = {},
		.keptBounds  = {},
		.eye         = source.eye,
		.spread      = 0,
		.least       = source.least,
		.eyeSteps    = {},
		.leaves      = emptyStore(source.keepPages),
		.steps       = steps,
		.bounds      = bounds,
		.held        = {},
		.forgiving   = source.forgiving,
		.refused     = refusedSteps(source),
		.told        = {},
		.evaluated   = 0,
		.seconds     = 0,
		.bytes       = 0,
	};
}

bool sameTileSteps(const HeldTiles& tiles, const Scene& scene) {
	if (tiles.steps.size() != scene.tiles.size()) {
		return false;
	}
	for (std::size_t block = 0; block < scene.tiles.size(); ++block) {
		const double* step = scene.tiles[block].step;
		if (tiles.steps[block] != std::array<double, 3> { step[0], step[1], step[2] } || tiles.bounds[block] != blockBounds(scene.tiles[block])) {
			return false;
		}
	}
	return true;
}

static Box boundedBox(const TileBlock& block) {
	Box box = {};
	for (int axis = 0; axis < 3; ++axis) {
		box.axes[axis].lower = block.step[axis] * double(block.from[axis]);
		box.axes[axis].upper = block.step[axis] * double(block.to[axis] + 1);
	}
	return box;
}

static bool blockAboveTiles(const TileBlock& block, const Box& box) {
	const Box bounded = boxOverlap(box, boundedBox(block));
	for (int axis = 0; axis < 3; ++axis) {
		if (bounded.axes[axis].upper - bounded.axes[axis].lower > tileReach * block.step[axis]) {
			return true;
		}
	}
	return false;
}

bool cellAboveTiles(const Scene& scene, const Box& box) {
	return std::any_of(scene.tiles.begin(), scene.tiles.end(), [&](const TileBlock& block) {
		return blockAboveTiles(block, box);
	});
}

static TileRange metRange(const TileBlock& block, const Box& box) {
	TileRange range = {};
	for (int axis = 0; axis < 3; ++axis) {
		const double lowest  = std::ceil(box.axes[axis].lower / block.step[axis]) - 1;
		const double highest = std::floor(box.axes[axis].upper / block.step[axis]);
		range.lowest[axis]   = std::int64_t(std::clamp(lowest, double(block.from[axis]), double(block.to[axis]) + 1));
		range.highest[axis]  = std::int64_t(std::clamp(highest, double(block.from[axis]) - 1, double(block.to[axis])));
	}
	return range;
}

static bool emptyRange(const TileRange& range) {
	for (int axis = 0; axis < 3; ++axis) {
		if (range.lowest[axis] > range.highest[axis]) {
			return true;
		}
	}
	return false;
}

bool cellBesideTiles(const Scene& scene, const Box& box) {
	return std::all_of(scene.tiles.begin(), scene.tiles.end(), [&](const TileBlock& block) {
		return emptyRange(metRange(block, box));
	});
}

static std::array<std::int64_t, 4> placeKey(const TilePlace& place) {
	return { std::int64_t(place.block), place.index[0], place.index[1], place.index[2] };
}

static Box tileBox(const TileBlock& block, const TilePlace& place) {
	Box box = {};
	for (int axis = 0; axis < 3; ++axis) {
		box.axes[axis].lower = block.step[axis] * double(place.index[axis]);
		box.axes[axis].upper = block.step[axis] * double(place.index[axis] + 1);
	}
	return box;
}

static void appendBlockTiles(std::vector<TilePlace>& places, std::uint32_t block, const TileRange& range) {
	for (std::int64_t k = range.lowest[2]; k <= range.highest[2]; ++k) {
		for (std::int64_t j = range.lowest[1]; j <= range.highest[1]; ++j) {
			for (std::int64_t i = range.lowest[0]; i <= range.highest[0]; ++i) {
				const TilePlace place = {
					.block = block,
					.index = { i, j, k },
				};

				places.push_back(place);
			}
		}
	}
}

static std::vector<TilePlace> tilesMeeting(const Scene& scene, const Box& box) {
	std::vector<TilePlace> places;
	for (std::uint32_t block = 0; block < scene.tiles.size(); ++block) {
		appendBlockTiles(places, block, metRange(scene.tiles[block], box));
	}
	return places;
}

static void toldOnce(Growth& growth, const std::string& key, const std::string& error) {
	const std::lock_guard<std::mutex> hold(growth.lock);
	if (!growth.tiles.forgiving) {
		std::fprintf(stderr, "%s\n", error.c_str());
		std::fflush(stderr);
		std::_Exit(1);
	}
	if (growth.tiles.told.insert(key).second) {
		std::fprintf(stderr, "%s\n", error.c_str());
	}
}

static void toldError(Growth& growth, const std::string& error) {
	toldOnce(growth, error, error);
}

static std::optional<KeptBound> foundBound(Growth& growth, const TilePlace& place) {
	const std::lock_guard<std::mutex> hold(growth.lock);
	const auto found = growth.tiles.keptBounds.find(placeKey(place));
	if (found == growth.tiles.keptBounds.end()) {
		return std::nullopt;
	}
	return found->second;
}

static std::uint64_t readKey(const TileBlock& block, const NotedReads& reads, const math::Vector& eye);

static KeptBound keptOf(HeldTiles& tiles, const TileBlock& block, const TileBound& bound) {
	const NotedReads* read = &*tiles.readNames.insert(bound.reads).first;
	block.reads->names.insert(bound.reads.names.begin(), bound.reads.names.end());
	return KeptBound {
		.low     = bound.low,
		.high    = bound.high,
		.source  = block.source,
		.reads   = read,
		.readKey = readKey(block, bound.reads, tiles.eye),
	};
}

static KeptBound storedBound(Growth& growth, const TilePlace& place, const TileBound& bound) {
	const std::lock_guard<std::mutex> hold(growth.lock);
	const KeptBound kept      = keptOf(growth.tiles, growth.scene.tiles[place.block], bound);
	const auto [found, fresh] = growth.tiles.keptBounds.emplace(placeKey(place), kept);
	growth.tiles.bytes += fresh ? boundRecordBytes : 0;
	return found->second;
}

static double finestTolerance(const HeldTiles& tiles) {
	return std::ldexp(1.0, int(std::floor(std::log2(tiles.least))));
}

static KeptBound keptBound(Growth& growth, const TilePlace& place) {
	if (const std::optional<KeptBound> found = foundBound(growth, place)) {
		return *found;
	}
	const TileBound bound = evaluatedBound(growth.scene, place, finestTolerance(growth.tiles));
	if (!bound.error.empty()) {
		toldError(growth, bound.error);
	}
	return storedBound(growth, place, bound);
}

static Box heldToBound(const Box& tile, const KeptBound& bound) {
	Box held           = tile;
	held.axes[2].lower = std::max(tile.axes[2].lower, bound.low);
	held.axes[2].upper = std::min(tile.axes[2].upper, bound.high);
	return held.axes[2].lower > held.axes[2].upper ? nothingBox() : held;
}

static Box keptTileBox(Growth& growth, const TilePlace& place) {
	const TileBlock& block = growth.scene.tiles[place.block];
	const Box tile         = tileBox(block, place);
	return boundedBlock(block) ? heldToBound(tile, keptBound(growth, place)) : tile;
}

static std::string heightText(double height) {
	char text[32];
	std::snprintf(text, sizeof(text), "%g m", height);
	return text;
}

static std::string outsideText(const Box& box, const Box& held) {
	if (box.axes[2].upper > held.axes[2].upper) {
		return heightText(box.axes[2].upper) + " above " + heightText(held.axes[2].upper);
	}
	if (box.axes[2].lower < held.axes[2].lower) {
		return heightText(box.axes[2].lower) + " below " + heightText(held.axes[2].lower);
	}
	return {};
}

static std::string reachedOutside(const std::vector<Box>& boxes, const Box& tile, const Box& held) {
	for (const Box& box : boxes) {
		const Box clipped = boxOverlap(box, tile);
		if (!boxEmpty(clipped) && !outsideText(clipped, held).empty()) {
			return outsideText(clipped, held);
		}
	}
	return {};
}

static void checkedBound(Growth& growth, const TileBlock& block, const std::string& outside) {
	if (outside.empty()) {
		return;
	}
	const std::string error = blockText(block) + "a tile's shape reaches outside its bound";
	toldOnce(growth, error, error + ", " + outside);
}

static std::vector<Box> boxesHeldTo(const std::vector<Box>& boxes, const Box& held) {
	std::vector<Box> clipped;
	for (const Box& box : boxes) {
		clipped.push_back(boxOverlap(box, held));
	}
	return clipped;
}

static double tileSecondsSince(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

static double distanceToBox(const Box& box, const math::Vector& point) {
	const math::Vector nearest = {
		std::clamp(point.x, box.axes[0].lower, box.axes[0].upper),
		std::clamp(point.y, box.axes[1].lower, box.axes[1].upper),
		std::clamp(point.z, box.axes[2].lower, box.axes[2].upper),
	};
	return math::length(nearest - point);
}

static int plainLevel(double tolerance) {
	return int(std::floor(std::log2(tolerance)));
}

int tileLevel(const HeldTiles& tiles, const Box& box, int level) {
	const double distance  = distanceToBox(box, snappedEye(tiles.eye, levelEyeStep));
	const double tolerance = std::max(tiles.least, tiles.spread * distance);
	if (level == noLevel || tolerance < std::ldexp(1.0, level)) {
		return plainLevel(tolerance);
	}
	return std::max(level, plainLevel(tolerance / coarserMargin));
}

static Box levelBox(const Box& tile, const Box& held) {
	return boxEmpty(held) ? tile : held;
}

static RanTile ranTile(Growth& growth, const TilePlace& place, int before) {
	const TileBlock& block                            = growth.scene.tiles[place.block];
	const Box held                                    = keptTileBox(growth, place);
	const int level                                   = tileLevel(growth.tiles, levelBox(tileBox(block, place), held), before);
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();

	const TileView view = {
		.eye       = growth.tiles.eye,
		.tolerance = std::ldexp(1.0, level),
	};

	TileContent content  = evaluatedTile(growth.scene, place, view);
	const double seconds = tileSecondsSince(start);
	if (!content.error.empty()) {
		toldError(growth, content.error);
	}
	const std::vector<Box> boxes          = objectBoxes(content.scene, 1).boxes;
	const std::vector<std::uint64_t> keys = objectKeys(content.scene);
	checkedBound(growth, block, reachedOutside(boxes, tileBox(block, place), held));
	return RanTile {
		.content = std::move(content),
		.keys    = keys,
		.boxes   = boxesHeldTo(boxes, held),
		.level   = level,
		.seconds = seconds,
	};
}

static Span noTileLeaves() {
	return Span {
		.first = 0,
		.count = 0,
	};
}

static ObjectSlot freeObjectSlot() {
	return ObjectSlot {
		.key     = 0,
		.object  = noObject,
		.leaves  = noLeaf,
		.tile    = noTile,
		.program = nullptr,
	};
}

static std::uint32_t takenSlot(Growth& growth) {
	while (!growth.tiles.freeSlots.empty()) {
		const std::uint32_t slot = growth.tiles.freeSlots.back();
		growth.tiles.freeSlots.pop_back();
		if (growth.slots[slot].object == noObject) {
			return slot;
		}
	}
	if (growth.slots.size() == growth.slots.capacity() || growth.slots.size() >= growth.boxes.boxes.capacity()) {
		refusedGrowth("object slots", growth.slots.capacity() * sizeof(ObjectSlot));
	}
	growth.slots.push_back(freeObjectSlot());
	growth.boxes.boxes.resize(growth.slots.size(), nothingBox());
	return std::uint32_t(growth.slots.size() - 1);
}

static void freedSlot(Growth& growth, std::uint32_t slot) {
	growth.slots[slot]       = freeObjectSlot();
	growth.boxes.boxes[slot] = nothingBox();
	growth.tiles.freeSlots.push_back(slot);
}

static std::vector<TileLeaf> tileLeafRow(const Scene& scene) {
	std::vector<TileLeaf> row;
	for (std::uint32_t leaf = 0; leaf < scene.leaves.size(); ++leaf) {
		const TileLeaf held = {
			.scene = &scene,
			.leaf  = leaf,
		};

		row.push_back(held);
	}
	return row;
}

static void renumberedLeaves(std::vector<Program>& programs, std::uint32_t first) {
	for (Program& program : programs) {
		for (Step& step : program.steps) {
			step.leaf = step.leaf == noLeaf ? noLeaf : first + step.leaf;
		}
	}
}

static std::size_t programBytes(const std::vector<Program>& programs) {
	std::size_t bytes = programs.capacity() * sizeof(Program);
	for (const Program& program : programs) {
		bytes += program.steps.capacity() * sizeof(Step) + program.name.capacity();
	}
	return bytes;
}

static std::size_t sceneBytes(const Scene& scene) {
	const std::size_t shapes = scene.leaves.capacity() * (sizeof(Leaf) + sizeof(TileLeaf)) + scene.nodes.capacity() * sizeof(Node) + scene.arguments.capacity() * sizeof(double);
	return shapes + scene.objects.capacity() * sizeof(std::uint32_t) + programBytes(scene.programs) + programBytes(scene.objectPrograms);
}

static std::size_t shapeBytes(const HeldTile& tile) {
	const std::size_t objects = tile.keys.capacity() * sizeof(std::uint64_t) + tile.boxes.capacity() * sizeof(Box) + tile.slots.capacity() * sizeof(std::uint32_t);
	return sceneBytes(tile.content.scene) + objects;
}

static std::uint64_t eyeKey(const math::Vector& eye, double step) {
	const math::Vector snapped = snappedEye(eye, step);
	const std::uint64_t x      = mixedKey(noBinding, std::bit_cast<std::uint64_t>(snapped.x));
	return mixedKey(mixedKey(x, std::bit_cast<std::uint64_t>(snapped.y)), std::bit_cast<std::uint64_t>(snapped.z));
}

static std::uint64_t bindingKey(const TileBlock& block, const std::string& name) {
	const auto found = block.bindings.find(name);
	return found == block.bindings.end() ? noBinding : found->second;
}

static std::uint64_t readKey(const TileBlock& block, const NotedReads& reads, const math::Vector& eye) {
	std::uint64_t key = noBinding;
	for (const std::string& name : reads.names) {
		key = mixedKey(key, bindingKey(block, name));
	}
	for (const double step : reads.eyeSteps) {
		key = mixedKey(key, eyeKey(eye, step));
	}
	return key;
}

static math::Vector tileCorner(const TileBlock& block, const TilePlace& place) {
	const Box box = tileBox(block, place);
	return { box.axes[0].lower, box.axes[1].lower, box.axes[2].lower };
}

static std::uint64_t bandKey(const NotedReads& reads, const math::Vector& eye, const math::Vector& corner) {
	std::uint64_t key = noBinding;
	for (const BandRead& band : reads.bands) {
		key = mixedKey(key, bandOfRead(band, eye, corner));
	}
	return key;
}

static void noteEyeSteps(HeldTiles& tiles, const NotedReads& reads) {
	if (reads.tolerance) {
		tiles.eyeSteps.insert(levelEyeStep);
	}
	tiles.eyeSteps.insert(reads.eyeSteps.begin(), reads.eyeSteps.end());
	for (const BandRead& band : reads.bands) {
		tiles.eyeSteps.insert(band.step);
	}
}

static void readBindings(HeldTiles& tiles, HeldTile& tile, const TileBlock& block) {
	tile.source  = block.source;
	tile.reads   = &*tiles.readNames.insert(tile.content.reads).first;
	tile.readKey = mixedKey(readKey(block, *tile.reads, tiles.eye), bandKey(*tile.reads, tiles.eye, tileCorner(block, tile.place)));
	noteEyeSteps(tiles, *tile.reads);
	block.reads->names.insert(tile.reads->names.begin(), tile.reads->names.end());
	tile.content.reads = noReads();
}

static void placedTile(Growth& growth, std::uint32_t number, RanTile ran, const std::vector<std::uint32_t>& slots) {
	HeldTile& tile = *growth.tiles.tiles[number];
	tile.content   = std::move(ran.content);
	tile.keys      = ran.keys;
	tile.boxes     = ran.boxes;
	tile.leaves    = storedRow(growth.scene.tileLeaves->leaves, growth.tiles.leaves, tileLeafRow(tile.content.scene), "tile leaves");
	renumberedLeaves(tile.content.scene.objectPrograms, tileLeafBase + tile.leaves.first);
	for (Program& program : tile.content.scene.objectPrograms) {
		program = reachedProgram(program, growth.reach);
	}
	tile.slots = slots;
	tile.level = ran.level;
	for (std::uint32_t object = 0; object < tile.slots.size(); ++object) {
		tile.slots[object]     = tile.slots[object] == noObject ? takenSlot(growth) : tile.slots[object];
		const Program& program = tile.content.scene.objectPrograms[object];

		const ObjectSlot held = {
			.key     = tile.keys[object],
			.object  = object,
			.leaves  = leastLeaf(program),
			.tile    = number,
			.program = &program,
		};

		growth.slots[tile.slots[object]]       = held;
		growth.boxes.boxes[tile.slots[object]] = tile.boxes[object];
	}
	readBindings(growth.tiles, tile, growth.scene.tiles[tile.place.block]);
	tile.bytes = shapeBytes(tile);
	growth.tiles.bytes += tile.bytes;
	growth.tiles.evaluated += 1;
	growth.tiles.seconds += ran.seconds;
	tile.state = TileState::Held;
	if (growth.tilePlaced) {
		growth.tilePlaced(number);
	}
}

static std::uint32_t takenNumber(HeldTiles& tiles, const TilePlace& place) {
	const bool fresh           = tiles.freeNumbers.empty();
	const std::uint32_t number = fresh ? std::uint32_t(tiles.tiles.size()) : tiles.freeNumbers.back();
	if (fresh) {
		tiles.tiles.emplace_back();
	}
	if (!fresh) {
		tiles.freeNumbers.pop_back();
	}

	const HeldTile running = {
		.place   = place,
		.state   = TileState::Running,
		.content = {},
		.keys    = {},
		.boxes   = {},
		.slots   = {},
		.leaves  = noTileLeaves(),
		.source  = 0,
		.reads   = nullptr,
		.readKey = noBinding,
		.level   = noLevel,
		.bytes   = 0,
		.marked  = false,
		.named   = false,
	};

	tiles.tiles[number]            = std::make_unique<HeldTile>(running);
	tiles.numbers[placeKey(place)] = number;
	tiles.bytes += tileRecordBytes;
	return number;
}

static std::uint32_t claimedTile(Growth& growth, std::unique_lock<std::mutex>& hold, const TilePlace& place) {
	const auto found = growth.tiles.numbers.find(placeKey(place));
	if (found == growth.tiles.numbers.end()) {
		return takenNumber(growth.tiles, place);
	}
	HeldTile& tile = *growth.tiles.tiles[found->second];
	growth.tiles.held.wait(hold, [&]() {
		return tile.state != TileState::Running;
	});
	if (tile.state == TileState::Held) {
		return noTile;
	}
	tile.state = TileState::Running;
	return found->second;
}

static const HeldTile& heldTile(Growth& growth, const TilePlace& place) {
	std::unique_lock<std::mutex> hold(growth.lock);
	const std::uint32_t number = claimedTile(growth, hold, place);
	if (number == noTile) {
		return *growth.tiles.tiles[growth.tiles.numbers.at(placeKey(place))];
	}
	const HeldTile& tile = *growth.tiles.tiles[number];
	const int before     = tile.level;
	hold.unlock();
	RanTile ran                            = ranTile(growth, place, before);
	const std::vector<std::uint32_t> slots = std::vector<std::uint32_t>(ran.keys.size(), noObject);
	hold.lock();
	placedTile(growth, number, std::move(ran), slots);
	growth.tiles.held.notify_all();
	return tile;
}

static bool tileMeetsCell(Growth& growth, const TilePlace& place, const Box& box) {
	return !boundedBlock(growth.scene.tiles[place.block]) || boxesMeet(keptTileBox(growth, place), box);
}

static std::vector<TilePlace> placesToRun(Growth& growth, const Box& box) {
	std::vector<TilePlace> places;
	for (const TilePlace& place : tilesMeeting(growth.scene, box)) {
		if (reachMeets(growth.reach, tileBox(growth.scene.tiles[place.block], place)) && tileMeetsCell(growth, place, box)) {
			places.push_back(place);
		}
	}
	return places;
}

static std::vector<const HeldTile*> heldTiles(Growth& growth, const std::vector<TilePlace>& places) {
	std::vector<const HeldTile*> held(places.size(), nullptr);
	const int lent = growth.idle.exchange(0);
	inParallel(1 + std::max(lent, 0), places.size(), [&](std::size_t k) {
		held[k] = &heldTile(growth, places[k]);
	});
	growth.idle.fetch_add(lent);
	return held;
}

std::vector<std::uint32_t> ranTiles(Tree& tree, const Box& box) {
	Growth& growth = *tree.growth;
	std::vector<std::uint32_t> slots;
	for (const HeldTile* tile : heldTiles(growth, placesToRun(growth, box))) {
		for (std::size_t object = 0; object < tile->slots.size(); ++object) {
			if (boxesMeet(tile->boxes[object], box)) {
				slots.push_back(tile->slots[object]);
			}
		}
	}
	std::sort(slots.begin(), slots.end());
	return slots;
}

static double metCount(const Scene& scene, const Box& box) {
	double count = 0;
	for (const TileBlock& block : scene.tiles) {
		const TileRange range = metRange(block, box);
		double tiles          = emptyRange(range) ? 0 : 1;
		for (int axis = 0; axis < 3; ++axis) {
			tiles *= double(range.highest[axis] - range.lowest[axis] + 1);
		}
		count += tiles;
	}
	return count;
}

bool cellClearOfTiles(Tree& tree, const Box& box) {
	Growth& growth = *tree.growth;
	if (std::none_of(growth.scene.tiles.begin(), growth.scene.tiles.end(), boundedBlock) || metCount(growth.scene, box) > double(clearedTiles)) {
		return false;
	}
	const std::vector<TilePlace> places = tilesMeeting(growth.scene, box);
	return std::none_of(places.begin(), places.end(), [&](const TilePlace& place) {
		return !boundedBlock(growth.scene.tiles[place.block]) || boxesMeet(keptTileBox(growth, place), box);
	});
}

static TilePlace keyedPlace(const std::array<std::int64_t, 4>& key) {
	return TilePlace {
		.block = std::uint32_t(key[0]),
		.index = { key[1], key[2], key[3] },
	};
}

static bool staleBound(const KeptBound& bound, const TileBlock& block, const math::Vector& eye) {
	return bound.source != block.source || readKey(block, *bound.reads, eye) != bound.readKey;
}

static std::vector<std::array<std::int64_t, 4>> staleBounds(const Growth& growth) {
	std::vector<std::array<std::int64_t, 4>> stale;
	for (const auto& [key, bound] : growth.tiles.keptBounds) {
		if (staleBound(bound, growth.scene.tiles[std::size_t(key[0])], growth.tiles.eye)) {
			stale.push_back(key);
		}
	}
	return stale;
}

bool keptTileBounds(Tree& tree) {
	Growth& growth                                       = *tree.growth;
	const std::vector<std::array<std::int64_t, 4>> stale = staleBounds(growth);
	std::vector<TileBound> again(stale.size());
	inParallel(growth.workers, stale.size(), [&](std::size_t k) {
		again[k] = evaluatedBound(growth.scene, keyedPlace(stale[k]), finestTolerance(growth.tiles));
	});
	bool same = true;
	for (std::size_t k = 0; k < stale.size(); ++k) {
		KeptBound& kept = growth.tiles.keptBounds.at(stale[k]);
		same            = same && kept.low == again[k].low && kept.high == again[k].high;
		kept            = keptOf(growth.tiles, growth.scene.tiles[std::size_t(stale[k][0])], again[k]);
	}
	return same;
}

bool newTilesReached(const Tree& tree, const Box& box, const Reach& old) {
	const Growth& growth = *tree.growth;
	for (const TilePlace& place : tilesMeeting(growth.scene, box)) {
		const Box tile = tileBox(growth.scene.tiles[place.block], place);
		if (reachMeets(growth.reach, tile) && !reachMeets(old, tile)) {
			return true;
		}
	}
	return false;
}

bool eyeMoved(const HeldTiles& tiles, const Reach& reach) {
	if (tiles.eyeSteps.contains(levelEyeStep) && reach.spread != tiles.spread) {
		return true;
	}
	return std::any_of(tiles.eyeSteps.begin(), tiles.eyeSteps.end(), [&](double step) {
		return eyeKey(tiles.eye, step) != eyeKey(reach.eye, step);
	});
}

static Box heldLevelBox(const HeldTiles& tiles, const TileBlock& block, const TilePlace& place) {
	const Box tile   = tileBox(block, place);
	const auto found = tiles.keptBounds.find(placeKey(place));
	return found == tiles.keptBounds.end() ? tile : levelBox(tile, heldToBound(tile, found->second));
}

static bool levelMoved(const HeldTiles& tiles, const HeldTile& tile, const TileBlock& block) {
	return tile.reads->tolerance && tileLevel(tiles, heldLevelBox(tiles, block, tile.place), tile.level) != tile.level;
}

static bool staleTile(const HeldTile& tile, const TileBlock& block, const HeldTiles& tiles, std::map<const NotedReads*, std::uint64_t>& keys) {
	if (tile.source != block.source || levelMoved(tiles, tile, block)) {
		return true;
	}
	const auto found        = keys.find(tile.reads);
	const std::uint64_t key = found == keys.end() ? readKey(block, *tile.reads, tiles.eye) : found->second;
	keys[tile.reads]        = key;
	return mixedKey(key, bandKey(*tile.reads, tiles.eye, tileCorner(block, tile.place))) != tile.readKey;
}

static std::vector<KeyedObject> keyedTileObjects(const std::vector<std::uint64_t>& keys) {
	std::vector<KeyedObject> keyed;
	for (std::uint32_t object = 0; object < keys.size(); ++object) {
		const KeyedObject held = {
			.key    = keys[object],
			.object = object,
		};

		keyed.push_back(held);
	}
	std::stable_sort(keyed.begin(), keyed.end(), [](const KeyedObject& a, const KeyedObject& b) {
		return a.key < b.key;
	});
	return keyed;
}

static std::vector<std::uint32_t> keptTileSlots(const HeldTile& tile, const std::vector<std::uint64_t>& keys) {
	const std::vector<KeyedObject> held   = keyedTileObjects(tile.keys);
	const std::vector<KeyedObject> listed = keyedTileObjects(keys);
	std::vector<std::uint32_t> kept(keys.size(), noObject);
	std::size_t next = 0;
	for (const KeyedObject& object : held) {
		while (next < listed.size() && listed[next].key < object.key) {
			next += 1;
		}
		if (next < listed.size() && listed[next].key == object.key) {
			kept[listed[next].object] = tile.slots[object.object];
			next += 1;
		}
	}
	return kept;
}

static void releasedTileShapes(Growth& growth, HeldTile& tile) {
	freedRow(growth.scene.tileLeaves->leaves, growth.tiles.leaves, tile.leaves);
	growth.tiles.bytes -= tile.bytes;
	tile.leaves = noTileLeaves();
	tile.bytes  = 0;
}

static void retiredSlot(Growth& growth, std::uint32_t slot) {
	const std::uint32_t leaves = growth.slots[slot].leaves;
	growth.slots[slot]         = freeObjectSlot();
	growth.slots[slot].leaves  = leaves;
	growth.boxes.boxes[slot]   = nothingBox();
}

static void retiredShapes(Growth& growth, HeldTile& tile, const std::vector<std::uint32_t>& gone) {
	if (!growth.keepStale || gone.empty()) {
		for (const std::uint32_t slot : gone) {
			freedSlot(growth, slot);
		}
		return;
	}
	for (const std::uint32_t slot : gone) {
		retiredSlot(growth, slot);
	}
	const RetiredShapes retired = {
		.slots  = gone,
		.leaves = tile.leaves,
	};

	growth.tiles.retired.push_back(retired);
	tile.leaves = noTileLeaves();
}

static bool namesAny(const std::vector<bool>& named, const std::vector<std::uint32_t>& slots) {
	for (const std::uint32_t slot : slots) {
		if (named[slot]) {
			return true;
		}
	}
	return false;
}

void releasedRetired(Tree& tree, const std::vector<bool>& named) {
	Growth& growth = *tree.growth;
	std::vector<RetiredShapes> still;
	for (const RetiredShapes& retired : growth.tiles.retired) {
		if (namesAny(named, retired.slots)) {
			still.push_back(retired);
			continue;
		}
		for (const std::uint32_t slot : retired.slots) {
			freedSlot(growth, slot);
		}
		freedRow(growth.scene.tileLeaves->leaves, growth.tiles.leaves, retired.leaves);
	}
	growth.tiles.retired = still;
}

static std::vector<std::uint32_t> refollowedTile(Growth& growth, std::uint32_t number, RanTile ran) {
	HeldTile& tile                        = *growth.tiles.tiles[number];
	const std::vector<std::uint32_t> kept = keptTileSlots(tile, ran.keys);
	std::vector<std::uint32_t> changed;
	for (const std::uint32_t slot : tile.slots) {
		if (std::find(kept.begin(), kept.end(), slot) == kept.end()) {
			changed.push_back(slot);
		}
	}
	retiredShapes(growth, tile, changed);
	releasedTileShapes(growth, tile);
	placedTile(growth, number, std::move(ran), kept);
	for (std::size_t object = 0; object < kept.size(); ++object) {
		if (kept[object] == noObject) {
			changed.push_back(tile.slots[object]);
		}
	}
	return changed;
}

std::vector<std::uint32_t> staleTiles(const Tree& tree) {
	const Growth& growth = *tree.growth;
	std::vector<std::uint32_t> stale;
	std::vector<std::map<const NotedReads*, std::uint64_t>> keys(growth.scene.tiles.size());
	for (std::uint32_t number = 0; number < growth.tiles.tiles.size(); ++number) {
		const HeldTile* tile = growth.tiles.tiles[number].get();
		if (tile && staleTile(*tile, growth.scene.tiles[tile->place.block], growth.tiles, keys[tile->place.block])) {
			stale.push_back(number);
		}
	}
	return stale;
}

std::vector<std::uint32_t> followedTiles(Tree& tree, const std::vector<std::uint32_t>& stale) {
	Growth& growth = *tree.growth;
	std::vector<RanTile> ran(stale.size());
	inParallel(growth.workers, stale.size(), [&](std::size_t k) {
		const HeldTile& tile = *growth.tiles.tiles[stale[k]];
		ran[k]               = ranTile(growth, tile.place, tile.level);
	});

	std::vector<std::uint32_t> changed;
	for (std::size_t k = 0; k < stale.size(); ++k) {
		const std::vector<std::uint32_t> moved = refollowedTile(growth, stale[k], std::move(ran[k]));
		changed.insert(changed.end(), moved.begin(), moved.end());
	}
	std::sort(changed.begin(), changed.end());
	changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
	return changed;
}

void markListedTiles(Tree& tree, const Span& list) {
	Growth& growth = *tree.growth;
	for (std::uint32_t k = 0; k < list.count; ++k) {
		const std::uint32_t tile = growth.slots[growth.objects[list.first + k]].tile;
		if (tile != noTile) {
			growth.tiles.tiles[tile]->named = true;
		}
	}
}

void markRanTiles(Tree& tree, const Box& box) {
	Growth& growth = *tree.growth;
	for (const TilePlace& place : tilesMeeting(growth.scene, box)) {
		const auto found = growth.tiles.numbers.find(placeKey(place));
		if (found != growth.tiles.numbers.end()) {
			growth.tiles.tiles[found->second]->marked = true;
		}
	}
}

static void forgetTile(Growth& growth, std::uint32_t number) {
	HeldTile& tile = *growth.tiles.tiles[number];
	for (const std::uint32_t slot : tile.slots) {
		freedSlot(growth, slot);
	}
	releasedTileShapes(growth, tile);
	growth.tiles.numbers.erase(placeKey(tile.place));
	growth.tiles.tiles[number].reset();
	growth.tiles.freeNumbers.push_back(number);
	growth.tiles.bytes -= tileRecordBytes;
}

static void droppedTile(Growth& growth, HeldTile& tile) {
	for (const std::uint32_t slot : tile.slots) {
		freedSlot(growth, slot);
	}
	releasedTileShapes(growth, tile);
	tile.content = TileContent();
	tile.keys.clear();
	tile.boxes.clear();
	tile.slots.clear();
	tile.state = TileState::Dropped;
}

void sweptTiles(Tree& tree) {
	Growth& growth = *tree.growth;
	for (std::uint32_t number = 0; number < growth.tiles.tiles.size(); ++number) {
		HeldTile* tile = growth.tiles.tiles[number].get();
		if (!tile) {
			continue;
		}
		if (!tile->marked && !tile->named) {
			forgetTile(growth, number);
			continue;
		}
		if (!tile->named && tile->state == TileState::Held) {
			droppedTile(growth, *tile);
		}
		tile->marked = false;
		tile->named  = false;
	}
}

}
