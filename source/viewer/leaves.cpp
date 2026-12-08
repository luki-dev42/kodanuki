#include "viewer/leaves.h"
#include "plugins/geometry/tree/lazy.h"
#include "plugins/geometry/tree/tiles.h"

#include <algorithm>

namespace kodanuki::viewer {

constexpr std::uint64_t mixingFactor = 0x9E3779B97F4A7C15ull;

std::vector<bool> ownSpaceMaterials(const Looks& looks) {
	std::vector<bool> own;
	for (const Material& material : looks.materials) {
		own.push_back(material.albedo.program >= 0 && !material.albedo.world);
	}
	return own;
}

static std::vector<std::uint32_t> freedPlacements(std::size_t room) {
	std::vector<std::uint32_t> free;
	for (std::size_t k = room; k > 0; --k) {
		free.push_back(std::uint32_t(k - 1));
	}
	return free;
}

Leaves emptyLeaves(const Scene& scene, const Looks& looks) {
	const std::vector<bool> own = ownSpaceMaterials(looks);
	const bool room             = !scene.tiles.empty() && std::ranges::find(own, true) != own.end();
	return Leaves {
		.tileWords      = {},
		.ownSpace       = own,
		.tilePlacements = std::vector<PlacementRecord>(room ? tilePlacementRoom : 0),
		.freePlacements = freedPlacements(room ? tilePlacementRoom : 0),
		.slotLast       = {},
		.seenSlots      = {},
		.seenTiles      = {},
	};
}

static std::array<float, 4> placementRow(const Placement& placement, int k) {
	return { float(placement.linear[k][0]), float(placement.linear[k][1]), float(placement.linear[k][2]), float(placement.origin[k]) };
}

static PlacementRecord placementRecord(const Placement& placement, std::uint32_t material) {
	return PlacementRecord {
		.x        = placementRow(placement, 0),
		.y        = placementRow(placement, 1),
		.z        = placementRow(placement, 2),
		.material = { material, 0, 0, 0 },
	};
}

static bool readInOwnSpace(const Leaves& leaves, std::uint32_t material) {
	return material < leaves.ownSpace.size() && leaves.ownSpace[material];
}

std::vector<std::uint32_t> sceneLeafWords(const Scene& scene, const Leaves& leaves) {
	std::vector<std::uint32_t> words;
	for (std::size_t k = 0; k < scene.leaves.size(); ++k) {
		const std::uint32_t material = scene.leaves[k].material;
		const std::uint32_t placed   = placedLeaf | std::uint32_t(leaves.tilePlacements.size() + k);
		words.push_back(readInOwnSpace(leaves, material) ? placed : material);
	}
	return words;
}

std::vector<PlacementRecord> scenePlacements(const Scene& scene) {
	std::vector<PlacementRecord> placements;
	for (const Leaf& leaf : scene.leaves) {
		placements.push_back(placementRecord(leaf.placement, leaf.material));
	}
	return placements;
}

static std::uint32_t lastLeaf(const ObjectSlot& object) {
	std::uint32_t most = object.leaves;
	if (object.program == nullptr) {
		return most;
	}
	for (const Step& step : object.program->steps) {
		most = step.leaf != noLeaf && step.leaf > most ? step.leaf : most;
	}
	return most;
}

static std::size_t tileLeavesEnd(const HeldTile& tile) {
	return std::size_t(tile.leaves.first) + tile.leaves.count;
}

static std::uint32_t tileWord(Leaves& leaves, const Leaf& leaf) {
	if (!readInOwnSpace(leaves, leaf.material) || leaves.freePlacements.empty()) {
		return leaf.material;
	}
	const std::uint32_t placement    = leaves.freePlacements.back();
	leaves.tilePlacements[placement] = placementRecord(leaf.placement, leaf.material);
	leaves.freePlacements.pop_back();
	return placedLeaf | placement;
}

static void readTileLeaves(Leaves& leaves, const HeldTile& tile) {
	if (leaves.tileWords.size() < tileLeavesEnd(tile)) {
		leaves.tileWords.resize(tileLeavesEnd(tile), 0);
	}
	const std::vector<Leaf>& read = tile.content.scene.leaves;
	for (std::uint32_t k = 0; k < tile.leaves.count && k < read.size(); ++k) {
		std::uint32_t& word = leaves.tileWords[tile.leaves.first + k];
		if ((word & placedLeaf) != 0) {
			leaves.freePlacements.push_back(word & ~placedLeaf);
		}
		word = tileWord(leaves, read[k]);
	}
}

static std::uint64_t tileKey(const HeldTile& tile) {
	return ((std::uint64_t(tile.leaves.first) << 32) | tile.leaves.count) ^ (tile.readKey * mixingFactor) ^ tile.source;
}

static IndexRange joinedRange(const IndexRange& range, const IndexRange& more) {
	return IndexRange {
		.first = std::min(range.first, more.first),
		.end   = std::max(range.end, more.end),
	};
}

static IndexRange noRange() {
	return IndexRange {
		.first = ~std::size_t(0),
		.end   = 0,
	};
}

static IndexRange closedRange(const IndexRange& range) {
	const IndexRange empty = {
		.first = 0,
		.end   = 0,
	};
	return range.end == 0 ? empty : range;
}

static IndexRange tileRange(const HeldTile& tile) {
	return IndexRange {
		.first = tile.leaves.first,
		.end   = tileLeavesEnd(tile),
	};
}

IndexRange readTileWords(Leaves& leaves, const Tree& tree) {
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

static std::uint64_t slotKey(const ObjectSlot& object) {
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
