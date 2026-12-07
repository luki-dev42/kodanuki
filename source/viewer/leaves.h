#pragma once

#include "plugins/geometry/tree/tree.h"
#include "sdf/scene.h"
#include "shader/frame_layout.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace kodanuki::viewer {

/**
 * How many tile leaves whose pattern is read in their own space have a
 * placement at once, in a scene whose tiles may have them; the others
 * read theirs in the world.
 */
constexpr std::size_t tilePlacementRoom = std::size_t(1) << 16;

/**
 * What the GPU reads of the tree's leaves beyond its arrays: the word
 * of each tile leaf (its material, or `placedLeaf` with its placement),
 * the tile leaves' placements, and each object slot's last leaf, which
 * a face no faced word paints wears (a tree's crown comes after its
 * trunk). Read and written under the tree's lock while builders run.
 *
 * A leaf whose material's pattern is read in its own space (not
 * `world`) has a placement: a scene leaf always, at its index past the
 * tile leaves' room; a tile leaf while the room has one free.
 */
struct Leaves {
	/**
	 * Each tile leaf's word, by its index less 0x80000000.
	 */
	std::vector<std::uint32_t> tileWords;
	/**
	 * Whether each material's pattern is read in the painted leaf's own
	 * space.
	 */
	std::vector<bool> ownSpace;
	/**
	 * The tile leaves' placements: `tilePlacementRoom` where the scene
	 * has tiles and a material read in its own space when the tree is
	 * built, else none.
	 */
	std::vector<PlacementRecord> tilePlacements;
	/**
	 * The tile leaves' placements no leaf holds.
	 */
	std::vector<std::uint32_t> freePlacements;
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
	 * Its leaves, whose words changed.
	 */
	IndexRange leaves;
	/**
	 * Its objects' slots, whose last leaves changed.
	 */
	std::vector<std::uint32_t> slots;
};

/**
 * Return leaves that know nothing yet, with room for the tile leaves'
 * placements where the scene's tiles may need it.
 *
 * @param scene The scene.
 * @param looks Its looks.
 */
Leaves emptyLeaves(const Scene& scene, const Looks& looks);

/**
 * Return whether each material's pattern is read in the painted leaf's
 * own space: a pattern not `world`.
 *
 * @param looks The looks.
 */
std::vector<bool> ownSpaceMaterials(const Looks& looks);

/**
 * Return a leaf's placement as the GPU reads it.
 *
 * @param placement Where it stands.
 * @param material Its material.
 */
PlacementRecord placementRecord(const Placement& placement, std::uint32_t material);

/**
 * Return the word of each of the scene's own leaves: its material, or
 * `placedLeaf` with its placement's index (past the tile leaves' room)
 * where its pattern is read in its own space.
 *
 * @param scene The scene.
 * @param leaves The leaves.
 */
std::vector<std::uint32_t> sceneLeafWords(const Scene& scene, const Leaves& leaves);

/**
 * Return the placement of each of the scene's own leaves.
 *
 * @param scene The scene.
 */
std::vector<PlacementRecord> scenePlacements(const Scene& scene);

/**
 * Read the words of the tile leaves of each held tile whose record or
 * leaf span changed since the last read, and return the range that
 * changed. A leaf read again lets its placement go before it takes one.
 *
 * Only the held tiles are read: a forgotten tile's leaves keep
 * pointers into its freed scene. A mutable reference, since the lists
 * grow in place as the tree does.
 *
 * @param leaves The leaves, read into.
 * @param tree The tree.
 */
IndexRange readTileWords(Leaves& leaves, const Tree& tree);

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
 * Read one tile just placed: its leaves' words and its slots' last
 * leaves.
 *
 * @param leaves The leaves, read into.
 * @param tree The tree.
 * @param tile The tile's number.
 */
PlacedLeaves readPlacedTile(Leaves& leaves, const Tree& tree, std::uint32_t tile);

}
