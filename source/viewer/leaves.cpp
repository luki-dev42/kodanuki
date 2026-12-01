#include "viewer/leaves.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/tiles.h"

#include <algorithm>

namespace kodanuki::viewer {

constexpr std::uint64_t mixingFactor = 0x9E3779B97F4A7C15ull;

Leaves emptyLeaves() {
	return Leaves {
		.tileMaterials = {},
		.slotLast      = {},
		.seenSlots     = {},
		.seenTiles     = {},
	};
}

std::uint32_t lastLeaf(const ObjectSlot& object) {
	std::uint32_t most = object.leaves;
	if (object.program == nullptr) {
		return most;
	}
	for (const Step& step : object.program->steps) {
		most = step.leaf != noLeaf && step.leaf > most ? step.leaf : most;
	}
	return most;
}

std::size_t tileLeavesEnd(const HeldTile& tile) {
	return std::size_t(tile.leaves.first) + tile.leaves.count;
}

void readTileLeaves(Leaves& leaves, const HeldTile& tile) {
	if (leaves.tileMaterials.size() < tileLeavesEnd(tile)) {
		leaves.tileMaterials.resize(tileLeavesEnd(tile), 0);
	}
	const std::vector<Leaf>& read = tile.content.scene.leaves;
	for (std::uint32_t k = 0; k < tile.leaves.count && k < read.size(); ++k) {
		leaves.tileMaterials[tile.leaves.first + k] = read[k].material;
	}
}

std::uint64_t tileKey(const HeldTile& tile) {
	return ((std::uint64_t(tile.leaves.first) << 32) | tile.leaves.count) ^ (tile.readKey * mixingFactor) ^ tile.source;
}

IndexRange joinedRange(const IndexRange& range, const IndexRange& more) {
	return IndexRange {
		.first = std::min(range.first, more.first),
		.end   = std::max(range.end, more.end),
	};
}

IndexRange noRange() {
	return IndexRange {
		.first = ~std::size_t(0),
		.end   = 0,
	};
}

IndexRange closedRange(const IndexRange& range) {
	const IndexRange empty = {
		.first = 0,
		.end   = 0,
	};
	return range.end == 0 ? empty : range;
}

IndexRange tileRange(const HeldTile& tile) {
	return IndexRange {
		.first = tile.leaves.first,
		.end   = tileLeavesEnd(tile),
	};
}

IndexRange readTileMaterials(Leaves& leaves, const Tree& tree) {
	const HeldTiles& held                              = tree.growth->tiles;
	const std::pair<const void*, std::uint64_t> unseen = { nullptr, 0 };
	leaves.seenTiles.resize(std::max(leaves.seenTiles.size(), held.tiles.size()), unseen);
	IndexRange changed = noRange();
	for (std::size_t number = 0; number < held.tiles.size(); ++number) {
		const HeldTile* tile = held.tiles[number].get();
		if (tile == nullptr || tile->state != TileState::Held || leaves.seenTiles[number] == std::pair<const void*, std::uint64_t>(tile, tileKey(*tile))) {
			continue;
		}
		leaves.seenTiles[number] = std::pair<const void*, std::uint64_t>(tile, tileKey(*tile));
		readTileLeaves(leaves, *tile);
		changed = joinedRange(changed, tileRange(*tile));
	}
	return closedRange(changed);
}

std::uint64_t slotKey(const ObjectSlot& object) {
	return object.key ^ std::uint64_t(object.leaves) * mixingFactor;
}

IndexRange readSlotLast(Leaves& leaves, const Tree& tree) {
	const std::vector<ObjectSlot>& slots = tree.growth->slots;
	leaves.seenSlots.resize(std::max(leaves.seenSlots.size(), slots.size()), ~0ull);
	leaves.slotLast.resize(std::max(leaves.slotLast.size(), slots.size()), 0);
	IndexRange changed = noRange();
	for (std::size_t slot = 0; slot < slots.size(); ++slot) {
		if (slots[slot].object == noObject || leaves.seenSlots[slot] == slotKey(slots[slot])) {
			continue;
		}
		leaves.seenSlots[slot] = slotKey(slots[slot]);
		leaves.slotLast[slot]  = lastLeaf(slots[slot]);
		const IndexRange one   = {
			.first = slot,
			.end   = slot + 1,
		};
		changed = joinedRange(changed, one);
	}
	return closedRange(changed);
}

PlacedLeaves readPlacedTile(Leaves& leaves, const Tree& tree, std::uint32_t tile) {
	const Growth& growth = *tree.growth;
	const HeldTile& held = *growth.tiles.tiles[tile];
	readTileLeaves(leaves, held);
	for (const std::uint32_t slot : held.slots) {
		leaves.slotLast.resize(std::max(leaves.slotLast.size(), std::size_t(slot) + 1), 0);
		leaves.slotLast[slot] = lastLeaf(growth.slots[slot]);
	}
	return PlacedLeaves {
		.leaves = tileRange(held),
		.slots  = held.slots,
	};
}

}
