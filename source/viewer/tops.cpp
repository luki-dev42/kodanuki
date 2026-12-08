#include "viewer/tops.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/tiles.h"

#include <algorithm>
#include <cmath>

namespace kodanuki::viewer {

constexpr int topsSize         = 1024;
constexpr float nothingStands  = -1e30f;
constexpr std::int64_t mostRan = std::int64_t(1) << 26;
constexpr double farthest      = 1e18;

struct Columns {
	int x0;
	int y0;
	int x1;
	int y1;
};

struct Raised {
	Box box;
	float top;
	int widened;
};

struct BlockTiles {
	const TileBlock& block;
	std::int64_t index;
	std::array<std::int64_t, 3> count;
};

Tops noTops() {
	return Tops {
		.lower   = { 0, 0 },
		.cell    = 1,
		.size    = 0,
		.levels  = 0,
		.pyramid = {},
		.key     = { ~0ull, 0, 0 },
	};
}

static std::array<std::uint64_t, 3> treeKey(const Tree& tree) {
	const Growth& growth  = *tree.growth;
	const HeldTiles& held = growth.tiles;
	return { held.evaluated, held.numbers.size() + (held.keptBounds.size() << 32), growth.slots.size() };
}

bool topsChanged(const Tops& tops, const Tree& tree) {
	return tops.key != treeKey(tree) || tops.size != topsSize;
}

static int columnOf(const Tops& tops, double value, int axis) {
	return int(std::clamp(std::floor((value - tops.lower[axis]) / tops.cell), -1.0, double(tops.size)));
}

static Columns columnsOf(const Tops& tops, const Raised& raised) {
	const Box& box = raised.box;
	return Columns {
		.x0 = std::max(0, columnOf(tops, std::max(box.axes[0].lower, -farthest), 0) - raised.widened),
		.y0 = std::max(0, columnOf(tops, std::max(box.axes[1].lower, -farthest), 1) - raised.widened),
		.x1 = std::min(tops.size - 1, columnOf(tops, std::min(box.axes[0].upper, farthest), 0) + raised.widened),
		.y1 = std::min(tops.size - 1, columnOf(tops, std::min(box.axes[1].upper, farthest), 1) + raised.widened),
	};
}

static void raiseColumns(Tops& tops, const Raised& raised) {
	const Box& box = raised.box;
	if (!(box.axes[0].upper >= box.axes[0].lower) || !(box.axes[1].upper >= box.axes[1].lower)) {
		return;
	}
	const Columns columns = columnsOf(tops, raised);
	for (int y = columns.y0; y <= columns.y1; ++y) {
		for (int x = columns.x0; x <= columns.x1; ++x) {
			float& held = tops.pyramid[std::size_t(y) * std::size_t(tops.size) + std::size_t(x)];
			held        = std::max(held, raised.top);
		}
	}
}

static void raiseObject(Tops& tops, const Box& box, double ceiling) {
	if (box.axes[2].upper < box.axes[2].lower) {
		return;
	}
	const Raised raised = {
		.box     = box,
		.top     = float(std::min(box.axes[2].upper, ceiling)),
		.widened = 0,
	};
	raiseColumns(tops, raised);
}

static void raiseSceneObjects(Tops& tops, const Tree& tree, double ceiling) {
	const Growth& growth = *tree.growth;
	for (std::size_t slot = 0; slot < growth.slots.size() && slot < growth.boxes.boxes.size(); ++slot) {
		const ObjectSlot& object = growth.slots[slot];
		if (object.object == noObject || object.tile != noTile) {
			continue;
		}
		raiseObject(tops, growth.boxes.boxes[slot], ceiling);
	}
}

static void raiseHeldTiles(Tops& tops, const Tree& tree, double ceiling) {
	for (const std::unique_ptr<HeldTile>& tile : tree.growth->tiles.tiles) {
		if (!tile || tile->state != TileState::Held) {
			continue;
		}
		for (const Box& box : tile->boxes) {
			raiseObject(tops, box, ceiling);
		}
	}
}

static std::size_t tileIndex(const BlockTiles& tiles, const std::array<std::int64_t, 3>& at) {
	return std::size_t((at[2] * tiles.count[1] + at[1]) * tiles.count[0] + at[0]);
}

static std::vector<std::uint8_t> ranTiles(const BlockTiles& tiles, const Tree& tree) {
	const HeldTiles& held = tree.growth->tiles;
	std::vector<std::uint8_t> ran(std::size_t(tiles.count[0] * tiles.count[1] * tiles.count[2]), 0);
	for (const auto& [place, number] : held.numbers) {
		if (place[0] != tiles.index || number >= held.tiles.size() || !held.tiles[number] || held.tiles[number]->state != TileState::Held) {
			continue;
		}
		const std::array<std::int64_t, 3> at = { place[1] - tiles.block.from[0], place[2] - tiles.block.from[1], place[3] - tiles.block.from[2] };
		const bool inside                    = at[0] >= 0 && at[0] < tiles.count[0] && at[1] >= 0 && at[1] < tiles.count[1] && at[2] >= 0 && at[2] < tiles.count[2];
		if (inside) {
			ran[tileIndex(tiles, at)] = 1;
		}
	}
	return ran;
}

static Box columnBox(const TileBlock& block, const std::array<std::int64_t, 3>& tile) {
	const math::Interval alongX = {
		.lower = block.step[0] * double(tile[0]),
		.upper = block.step[0] * double(tile[0] + 1),
	};
	const math::Interval alongY = {
		.lower = block.step[1] * double(tile[1]),
		.upper = block.step[1] * double(tile[1] + 1),
	};
	const math::Interval alongZ = {
		.lower = 0,
		.upper = 0,
	};
	return Box {
		.axes = { alongX, alongY, alongZ },
	};
}

static void raiseUnrunTile(Tops& tops, const BlockTiles& tiles, const Tree& tree, const std::array<std::int64_t, 3>& at) {
	const TileBlock& block                 = tiles.block;
	const std::array<std::int64_t, 3> tile = { at[0] + block.from[0], at[1] + block.from[1], at[2] + block.from[2] };
	const HeldTiles& held                  = tree.growth->tiles;
	const std::array<std::int64_t, 4> key  = { tiles.index, tile[0], tile[1], tile[2] };
	const auto bound                       = held.keptBounds.find(key);
	if (bound != held.keptBounds.end() && bound->second.low > bound->second.high) {
		return;
	}
	const double high    = block.step[2] * double(tile[2] + 1);
	const double ceiling = tree.region.lower[2] + tree.region.size[2];
	const double kept    = bound != held.keptBounds.end() ? std::min(high, bound->second.high) : high;
	const Raised raised  = {
		.box     = columnBox(block, tile),
		.top     = float(std::min(kept, ceiling)),
		.widened = 1,
	};
	raiseColumns(tops, raised);
}

static void raiseBlock(Tops& tops, const Tree& tree, const BlockTiles& tiles) {
	const std::vector<std::uint8_t> ran = ranTiles(tiles, tree);
	for (std::int64_t z = 0; z < tiles.count[2]; ++z) {
		for (std::int64_t y = 0; y < tiles.count[1]; ++y) {
			for (std::int64_t x = 0; x < tiles.count[0]; ++x) {
				const std::array<std::int64_t, 3> at = { x, y, z };
				if (!ran[tileIndex(tiles, at)]) {
					raiseUnrunTile(tops, tiles, tree, at);
				}
			}
		}
	}
}

static void raiseUnrunTiles(Tops& tops, const Tree& tree, const Scene& scene) {
	for (std::size_t index = 0; index < scene.tiles.size(); ++index) {
		const TileBlock& block = scene.tiles[index];
		const BlockTiles tiles = {
			.block = block,
			.index = std::int64_t(index),
			.count = { block.to[0] - block.from[0] + 1, block.to[1] - block.from[1] + 1, block.to[2] - block.from[2] + 1 },
		};
		if (tiles.count[0] <= 0 || tiles.count[1] <= 0 || tiles.count[2] <= 0 || tiles.count[0] * tiles.count[1] * tiles.count[2] > mostRan) {
			continue;
		}
		raiseBlock(tops, tree, tiles);
	}
}

static float highestOfFour(const std::vector<float>& pyramid, std::size_t at, std::size_t side) {
	return std::max(std::max(pyramid[at], pyramid[at + 1]), std::max(pyramid[at + side], pyramid[at + side + 1]));
}

static void builtPyramid(Tops& tops) {
	std::size_t offset = 0;
	std::size_t side   = std::size_t(tops.size);
	tops.levels        = 1;
	while (side > 1) {
		const std::size_t half   = side / 2;
		const std::size_t coarse = offset + side * side;
		tops.pyramid.resize(coarse + half * half);
		for (std::size_t y = 0; y < half; ++y) {
			for (std::size_t x = 0; x < half; ++x) {
				tops.pyramid[coarse + y * half + x] = highestOfFour(tops.pyramid, offset + 2 * y * side + 2 * x, side);
			}
		}
		offset = coarse;
		side   = half;
		tops.levels += 1;
	}
}

Tops madeTops(const Tree& tree, const Scene& scene) {
	Tops tops = {
		.lower   = { tree.region.lower[0], tree.region.lower[1] },
		.cell    = tree.region.size[0] / topsSize,
		.size    = topsSize,
		.levels  = 0,
		.pyramid = std::vector<float>(std::size_t(topsSize) * topsSize, nothingStands),
		.key     = treeKey(tree),
	};
	const double ceiling = tree.region.lower[2] + tree.region.size[2];
	raiseSceneObjects(tops, tree, ceiling);
	raiseUnrunTiles(tops, tree, scene);
	raiseHeldTiles(tops, tree, ceiling);
	builtPyramid(tops);
	return tops;
}

}
