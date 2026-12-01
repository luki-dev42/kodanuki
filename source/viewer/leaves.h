#pragma once

#include "plugins/geometry/tree/tree.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace kodanuki::viewer {

/**
 * What the GPU reads of the tree's leaves beyond its arrays: the
 * material of each tile leaf, and each object slot's last leaf, which
 * a face no faced word paints wears (a tree's crown comes after its
 * trunk). Read and written under the tree's lock while builders run.
 */
struct Leaves {
	/**
	 * Each tile leaf's material, by its index less 0x80000000.
	 */
	std::vector<std::uint32_t> tileMaterials;
	/**
	 * Each object slot's last leaf: the most its program names.
	 */
	std::vector<std::uint32_t> slotLast;
	/**
	 * Each slot's key and leaves as last read, ~0 for none.
	 */
	std::vector<std::uint64_t> seenSlots;
	/**
	 * Each held tile number's record and leaf span as last read.
	 */
	std::vector<std::pair<const void*, std::uint64_t>> seenTiles;
};

/**
 * A stretch of indices: the first and one past the last; empty where
 * they are equal.
 */
struct IndexRange {
	/**
	 * The first index.
	 */
	std::size_t first;
	/**
	 * One past the last index.
	 */
	std::size_t end;
};

/**
 * What a tile just placed changed.
 */
struct PlacedLeaves {
	/**
	 * Its leaves, whose materials changed.
	 */
	IndexRange leaves;
	/**
	 * Its objects' slots, whose last leaves changed.
	 */
	std::vector<std::uint32_t> slots;
};

/**
 * Return leaves that know nothing yet.
 */
Leaves emptyLeaves();

/**
 * Read the materials of the tile leaves of each held tile whose record
 * or leaf span changed since the last read, and return the range that
 * changed.
 *
 * Only the held tiles are read: a forgotten tile's leaves keep
 * pointers into its freed scene. A mutable reference, since the lists
 * grow in place as the tree does.
 *
 * @param leaves The leaves, read into.
 * @param tree The tree.
 */
IndexRange readTileMaterials(Leaves& leaves, const Tree& tree);

/**
 * Read the last leaf of each slot whose key or leaves changed since the
 * last read, and return the range that changed. A free or retired slot
 * keeps its last leaf: a stale node may still wear it.
 *
 * @param leaves The leaves, read into.
 * @param tree The tree.
 */
IndexRange readSlotLast(Leaves& leaves, const Tree& tree);

/**
 * Read one tile just placed: its leaves' materials and its slots' last
 * leaves.
 *
 * @param leaves The leaves, read into.
 * @param tree The tree.
 * @param tile The tile's number.
 */
PlacedLeaves readPlacedTile(Leaves& leaves, const Tree& tree, std::uint32_t tile);

}
