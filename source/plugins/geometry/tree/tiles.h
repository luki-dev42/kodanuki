#pragma once

#include "plugins/geometry/tree/build.h"
#include "plugins/geometry/tree/cut.h"
#include "plugins/geometry/tree/store.h"
#include "plugins/geometry/tree/tree.h"
#include "sdf/scene.h"
#include "syntax/tiling.h"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * Where a tile the tree holds is in its life.
 */
enum class TileState : std::uint8_t {
	/**
	 * A thread runs it; others that need it wait.
	 */
	Running,
	/**
	 * Its objects hold slots and its leaves are in the scene's tile
	 * leaves.
	 */
	Held,
	/**
	 * Its shapes were let go, since no node listed them: only what it
	 * was run from is kept, so that a node that ran it learns of a change.
	 * A node that needs it runs it again.
	 */
	Dropped,
};

/**
 * One tile a growing tree has run and holds.
 */
struct HeldTile {
	/**
	 * The block and the tile.
	 */
	TilePlace place;
	/**
	 * Where it is in its life.
	 */
	TileState state;
	/**
	 * Its shapes. Once it is held, its object programs name its leaves
	 * from tileLeafBase plus leaves.first on (sceneLeaf()) and are cut to
	 * the reach.
	 */
	TileContent content;
	/**
	 * Each object's key (objectKey()), taken before the programs were
	 * renumbered.
	 */
	std::vector<std::uint64_t> keys;
	/**
	 * Each object's box, held to the tile's own box: a tile's shapes are
	 * trusted to stay inside it.
	 */
	std::vector<Box> boxes;
	/**
	 * The slot each object holds (ObjectSlot), matching the objects.
	 */
	std::vector<std::uint32_t> slots;
	/**
	 * Where its leaves stand in the scene's tile leaves (TileLeaves).
	 */
	Span leaves;
	/**
	 * The block's source the tile was run from (TileBlock::source).
	 */
	std::uint64_t source;
	/**
	 * What the tile read (NotedReads), one record shared by every tile
	 * that read the same (HeldTiles::readNames); null while it first runs.
	 */
	const NotedReads* reads;
	/**
	 * A key of the key of each name it read (TileBlock::bindings),
	 * noBinding for a name the block did not bind, of the eye snapped to
	 * each step it read, and of the band of each band it read.
	 */
	std::uint64_t readKey;
	/**
	 * The level it was last run at (tileLevel()): its tolerance is 2 to
	 * that power. Kept while it is dropped, so a run again keeps the
	 * level's hysteresis; noLevel before its first run.
	 */
	int level;
	/**
	 * How many bytes its shapes hold, with its objects' keys, boxes and
	 * slots.
	 */
	std::size_t bytes;
	/**
	 * Whether a node that ran it stands, while the tree looks for tiles
	 * to forget.
	 */
	bool marked;
	/**
	 * Whether a node lists one of its objects, likewise.
	 */
	bool named;
};

/**
 * A tile's bound the tree keeps (TileBound): worked out once, before
 * the tile first runs or for a cell that may lie outside it, and kept
 * while the tree stands, after the tile is forgotten too.
 */
struct KeptBound {
	/**
	 * The lowest height the tile reaches, in world z.
	 */
	double low;
	/**
	 * The highest height; below low where the tile is empty.
	 */
	double high;
	/**
	 * The block's source the bound was worked out from
	 * (TileBlock::source).
	 */
	std::uint64_t source;
	/**
	 * What the bound read (HeldTiles::readNames).
	 */
	const NotedReads* reads;
	/**
	 * A key of the key of each of those bindings, as HeldTile::readKey.
	 */
	std::uint64_t readKey;
};

/**
 * What a tile run again had and has no more, while stale nodes may still
 * name it (Growth::keepStale): the slots of its objects that are gone, free
 * but not given back, each keeping its least leaf, and its former leaves.
 * Neither is taken again until no built node names those slots
 * (releasedRetired()), so a renderer drawing a stale node still finds its
 * leaves.
 */
struct RetiredShapes {
	/**
	 * The slots.
	 */
	std::vector<std::uint32_t> slots;
	/**
	 * The former leaves, in the scene's tile leaves.
	 */
	Span leaves;
};

/**
 * The tiles a growing tree holds, and what it needs to run more.
 *
 * A tile is run the first time a node whose cell meets it is built
 * narrow enough (cellAboveTiles()), on the thread that builds the node,
 * outside the growth lock; its objects then take slots and its leaves a
 * span of the scene's tile leaves under the lock. It is held until the
 * tree is over its memory; then, where no node lists one of its objects
 * but nodes that ran it stand, it keeps what it was run from and drops
 * its shapes, and where neither, it is forgotten (sweptTiles()).
 */
struct HeldTiles {
	/**
	 * The tiles, by their number; null where a number is free.
	 */
	std::vector<std::unique_ptr<HeldTile>> tiles;
	/**
	 * Each tile's number, by its block and index.
	 */
	std::map<std::array<std::int64_t, 4>, std::uint32_t> numbers;
	/**
	 * The free numbers.
	 */
	std::vector<std::uint32_t> freeNumbers;
	/**
	 * Slots that freed tile objects gave back, which a tile takes first;
	 * one the scene's objects took since is passed over.
	 */
	std::vector<std::uint32_t> freeSlots;
	/**
	 * What tiles run again had and stale nodes may still name.
	 */
	std::vector<RetiredShapes> retired;
	/**
	 * Each record of reads some tile or bound read (HeldTile::reads), kept
	 * once: its names, eye steps, bands and tolerance.
	 */
	std::set<NotedReads> readNames;
	/**
	 * The bounds of the tiles of blocks that state one (boundedBlock()),
	 * by block and index.
	 */
	std::map<std::array<std::int64_t, 4>, KeptBound> keptBounds;
	/**
	 * The eye a tile sees (`eye(step)`): the frame's camera's, set before
	 * the frame's tiles run.
	 */
	math::Vector eye;
	/**
	 * The tiles' tolerance per metre from the eye (Reach::spread), set
	 * with the eye.
	 */
	double spread;
	/**
	 * The tree's least tolerance: no tile's tolerance is below it.
	 */
	double least;
	/**
	 * Each step some tile read the eye at, levelEyeStep where some tile
	 * read its tolerance.
	 */
	std::set<double> eyeSteps;
	/**
	 * The free spans of the scene's tile leaves.
	 */
	SpanStore leaves;
	/**
	 * The step of each tiles block of the scene the tree was made for.
	 */
	std::vector<std::array<double, 3>> steps;
	/**
	 * The bounds of each tiles block of that scene: its from, then its to
	 * (TileBlock::from, TileBlock::to).
	 */
	std::vector<std::array<std::int64_t, 6>> bounds;
	/**
	 * Told when a tile is held, under the growth lock.
	 */
	std::condition_variable held;
	/**
	 * Whether a tile's error is printed and the tile left empty rather
	 * than ending the program (Choices.forgiving).
	 */
	bool forgiving;
	/**
	 * Whether the tree runs no tile: a block's step is too narrow for its
	 * least tolerance (noTiles()).
	 */
	bool refused;
	/**
	 * The errors printed, each printed once.
	 */
	std::set<std::string> told;
	/**
	 * How many times a tile was run since the tree was made.
	 */
	std::uint64_t evaluated;
	/**
	 * How many seconds the tiles' runs took since the tree was made, each
	 * run's wall time summed over the threads that ran them.
	 */
	double seconds;
	/**
	 * How many bytes the tiles hold: each held tile's shapes
	 * (HeldTile::bytes), every tile's record (tileRecordBytes) and every
	 * kept bound (boundRecordBytes).
	 */
	std::size_t bytes;
};

/**
 * The key a held tile keeps for a name its block does not bind
 * (HeldTile::read).
 */
constexpr std::uint64_t noBinding = 0;

/**
 * How many bytes a tile the tree knows holds beyond its shapes: its
 * record and its place in HeldTiles::tiles and HeldTiles::numbers.
 */
constexpr std::size_t tileRecordBytes = sizeof(HeldTile) + 64;

/**
 * How many bytes a kept bound (KeptBound) holds with its place in
 * HeldTiles::bounds.
 */
constexpr std::size_t boundRecordBytes = sizeof(KeptBound) + 96;

/**
 * How many tiles a cell may meet, at most, for the tree to look at their
 * bounds to learn whether the cell lies outside them all
 * (cellClearOfTiles()).
 */
constexpr std::size_t clearedTiles = 256;

/**
 * How many steps of a tile wide a cell may be along each axis, at most,
 * for its node to run the tiles it meets.
 */
constexpr double tileReach = 4;

/**
 * How many least tolerances a tile's step must be along every axis, at
 * least: a node at the deepest level, four least tolerances wide, then
 * meets no more than two tiles along an axis.
 */
constexpr double leastTileSteps = 16;

/**
 * The grid, in metres, the eye is snapped to (snappedEye()) for the
 * tiles' tolerance, so a tile's level changes only as the eye crosses
 * into another cell of it.
 */
constexpr double levelEyeStep = 64;

/**
 * How far past a power of two a tile's footprint must grow, as a
 * factor, before it goes one level coarser; it goes finer again as soon
 * as the footprint falls below its level's power. A camera hovering at
 * a boundary so runs no tile again and again.
 */
constexpr double coarserMargin = 1.15;

/**
 * The level of a tile that has not run yet (HeldTile::level).
 */
constexpr int noLevel = -1000000;

/**
 * Where a tree's tiles come from and what happens on an error.
 */
struct TileSource {
	/**
	 * The scene.
	 */
	const Scene& scene;
	/**
	 * The tree's least tolerance.
	 */
	double least;
	/**
	 * The eye the tiles see until a frame moves the reach: the open
	 * reach's (openReach()).
	 */
	math::Vector eye;
	/**
	 * Whether an error is printed once and the tiles left empty rather
	 * than ending the program (Choices.forgiving).
	 */
	bool forgiving;
	/**
	 * Whether the pages of freed tile leaves stay with the program
	 * (LazyInput::keepPages).
	 */
	bool keepPages;
};

/**
 * Return the tiles of a tree made for a scene: none held, the scene's
 * blocks' steps kept.
 *
 * A block whose step is narrower than leastTileSteps least tolerances
 * along some axis is an error, `file:line:column: a tile's step is at
 * least 16 times the least tolerance, <least> m`: it ends the program,
 * or, where the tree forgives, is printed and the tree runs no tile.
 *
 * @param source The scene, the least tolerance and whether errors are
 *        forgiven.
 */
HeldTiles noTiles(const TileSource& source);

/**
 * Return whether a scene's tiles blocks have the steps and bounds a
 * tree's tiles were made for: where not, the tree is made again.
 *
 * @param tiles The tree's tiles.
 * @param scene The scene.
 */
bool sameTileSteps(const HeldTiles& tiles, const Scene& scene);

/**
 * Return whether a cell is too wide to run the tiles it meets: where it
 * meets the box a block's bounds hold (all space, for a block without
 * bounds), that part is wider than tileReach steps of the block along
 * some axis. Its node then lists no tile objects and branches into every
 * slot that no object fills.
 *
 * @param scene The scene.
 * @param box The cell.
 */
bool cellAboveTiles(const Scene& scene, const Box& box);

/**
 * Return whether a cell meets no tile of any block within the block's
 * bounds (TileBlock::from, TileBlock::to): its node, and every node
 * below it, needs no tile and lists the scene's objects alone.
 *
 * @param scene The scene.
 * @param box The cell.
 */
bool cellBesideTiles(const Scene& scene, const Box& box);

/**
 * Return whether a cell lies outside the bound (KeptBound) of every tile
 * it meets within its block's bounds, working out the bounds not kept
 * yet: its node, and every node below it, needs no tile. A cell that
 * meets a tile of a block without `bound`, or more than clearedTiles
 * tiles, is not.
 *
 * A bound whose block makes an error ends the program where the tiles
 * are not forgiving; else the error is printed once and the tile is
 * empty.
 *
 * @param tree The growing tree.
 * @param box The cell.
 */
bool cellClearOfTiles(Tree& tree, const Box& box);

/**
 * Work the kept bounds (HeldTiles::keptBounds) out again where their
 * block's source or a binding they read changed, as a scene that
 * replaced the tree's does, and return whether every one came out as it
 * was: where not, the tree is made again.
 *
 * @param tree The growing tree, whose scene is the new one.
 */
bool keptTileBounds(Tree& tree);

/**
 * Have every tile a cell meets within its block's bounds whose box the
 * reach (Growth::reach) meets held, running those not held yet or
 * waiting for those another thread runs, and return the slots of their objects whose box
 * meets the cell, ascending. They run on the calling thread and on as
 * many more as the tree's threads that wait (Growth::idle). A tile's object programs are cut to the
 * reach (reachedProgram()) as it is placed.
 *
 * A tile whose bound (KeptBound) the cell lies outside does not run.
 * Its objects' boxes are held to the bound, and an object whose box
 * reaches outside it is an error, `file:line:column: a tile's shape
 * reaches outside its bound, <z> m above <high> m` (or below its low).
 *
 * A tile whose block makes an error ends the program where the tiles
 * are not forgiving; else the error is printed once and the tile holds
 * nothing (the objects past a bound: they are clipped to it).
 *
 * @param tree The growing tree.
 * @param box The cell.
 */
std::vector<std::uint32_t> ranTiles(Tree& tree, const Box& box);

/**
 * Whether a cell meets a tile whose box the reach (Growth::reach) meets
 * now but the old reach did not: a node that ran the cell's tiles under
 * the old reach did not run it.
 *
 * @param tree The growing tree.
 * @param box The cell.
 * @param old The reach before it moved.
 */
bool newTilesReached(const Tree& tree, const Box& box, const Reach& old);

/**
 * Return whether a tile that read the eye sees it elsewhere at a reach:
 * at some step a tile read it at (HeldTiles::eyeSteps), the reach's eye
 * snapped to that step (snappedEye()) differs from the tiles' eye
 * snapped to it, or a tile read its tolerance and the reach's pixel
 * footprint differs from the tiles'.
 *
 * @param tiles The tree's tiles.
 * @param reach The frame's reach.
 */
bool eyeMoved(const HeldTiles& tiles, const Reach& reach);

/**
 * Return the level a tile runs at, its tolerance being 2 to that power:
 * the render's coarseness in pixels' footprints (HeldTiles::spread) at
 * the point of the tile nearest the eye snapped to levelEyeStep, at least
 * the least tolerance, rounded down to a power of two. The tile is its box, held to its kept
 * bound where it has one. Only the distance counts, not the view's
 * direction, so turning changes no level.
 *
 * A tile that ran before keeps its level until the footprint falls below
 * its power (finer at once) or reaches coarserMargin times the next one
 * (coarser).
 *
 * @param tiles The tree's tiles.
 * @param box The tile, held to its bound.
 * @param level Its level before, noLevel for none.
 */
int tileLevel(const HeldTiles& tiles, const Box& box, int level);

/**
 * Return the numbers of the tiles a tree knows that a scene whose tiles
 * blocks were replaced, or the eye they see (HeldTiles::eye), makes
 * anew: those whose block's source, a binding they read, the eye
 * snapped to a step they read it at, or, where they read their
 * tolerance, their level (tileLevel()) differs from what they were run
 * from.
 *
 * @param tree The growing tree, whose scene is the new one.
 */
std::vector<std::uint32_t> staleTiles(const Tree& tree);

/**
 * Run some stale tiles (staleTiles()) again, between frames, and return
 * the slots that changed, ascending.
 *
 * They run on the tree's threads, and each one's objects are matched to
 * the ones it had by key: one of a key it had keeps its slot, one it had
 * no more frees its slot (retires it with the tile's former leaves where
 * stale nodes are kept, RetiredShapes) and a new one takes a slot; the
 * freed and the taken slots are the changed ones. Each tile is then held, its leaves
 * naming its new shapes, until the tiles are swept (sweptTiles()).
 *
 * @param tree The growing tree, whose scene is the new one.
 * @param stale The tiles, by their number.
 */
std::vector<std::uint32_t> followedTiles(Tree& tree, const std::vector<std::uint32_t>& stale);

/**
 * Mark the tiles whose objects a node's object list names, as named.
 *
 * @param tree The growing tree.
 * @param list The list, in Growth::objects.
 */
void markListedTiles(Tree& tree, const Span& list);

/**
 * Mark the held tiles a cell meets, for a node that ran them.
 *
 * @param tree The growing tree.
 * @param box The node's cell.
 */
void markRanTiles(Tree& tree, const Box& box);

/**
 * Forget every held tile that is not marked or named, freeing its slots
 * and its leaves, drop the shapes of every one that is marked but not
 * named, and clear the marks.
 *
 * @param tree The growing tree.
 */
void sweptTiles(Tree& tree);

/**
 * Give back the slots and leaves of each retired shapes (RetiredShapes)
 * none of whose slots a built node names.
 *
 * @param tree The growing tree.
 * @param named Whether a built node names each slot.
 */
void releasedRetired(Tree& tree, const std::vector<bool>& named);

}
