#pragma once

#include "math/vector.h"
#include "sdf/scene.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace kodanuki {

struct Context;
struct Evaluator;
struct ParsedFiles;

/**
 * A read of `eye_band(point, radii, step)` a tile noted.
 */
struct BandRead {
	/**
	 * The step the eye is snapped to.
	 */
	double step;
	/**
	 * The point, 2 or 3 numbers, in the tile's own space, so tiles that
	 * read the band of the same place in them note the same read.
	 */
	std::vector<double> point;
	/**
	 * The radii, rising.
	 */
	std::vector<double> radii;
};

/**
 * What a running tile, or a tile's bound, read that may change from one
 * evaluation to the next: the names of the top level, the eye and its
 * tolerance.
 */
struct NotedReads {
	/**
	 * The names of the top level it looked up, found or not.
	 */
	std::set<std::string> names;
	/**
	 * Each step it read the eye at (`eye(step)`).
	 */
	std::set<double> eyeSteps;
	/**
	 * Each band of the eye it read (`eye_band`).
	 */
	std::set<BandRead> bands;
	/**
	 * Whether it read its tolerance.
	 */
	bool tolerance;
};

/**
 * What the tiles of one `tiles` block run from: the block, and the
 * definitions and bindings of the file where it stands
 * (TileBlock::snapshot).
 */
struct TileSnapshot {
	/**
	 * The tiles statement.
	 */
	const Statement* block;
	/**
	 * The files the statements were read from, kept as long as a tile
	 * may run.
	 */
	std::shared_ptr<const ParsedFiles> parsed;
	/**
	 * The functions and shapes defined before the block, by name.
	 */
	std::unordered_map<std::string, const Statement*> definitions;
	/**
	 * The bindings of the top level where the block stands, `time` among
	 * them.
	 */
	Scope scope;
	/**
	 * The default grey material.
	 */
	std::int32_t defaultMaterial;
};

/**
 * One tile's shapes as its block made them.
 */
struct TileContent {
	/**
	 * The tile's own geometry: its programs, arguments, leaves, nodes
	 * and objects, each object compiled into one program as a load does,
	 * its leaves numbered from 0.
	 */
	Scene scene;
	/**
	 * What the tile read: the names of the top level, the eye's steps and
	 * bands, and its tolerance.
	 */
	NotedReads reads;
	/**
	 * The first error as `file:line:column: message`, empty where the
	 * tile ran; the scene then holds no object.
	 */
	std::string error;
};

/**
 * One tile's bound as its block's `bound` gives it: the tile holds
 * nothing below low nor above high, in world z.
 */
struct TileBound {
	/**
	 * The lowest height, in metres.
	 */
	double low;
	/**
	 * The highest height, in metres; a tile whose low lies above it is
	 * empty.
	 */
	double high;
	/**
	 * What the bound read (TileContent::reads); it reads no eye.
	 */
	NotedReads reads;
	/**
	 * The first error as `file:line:column: message`, empty where the
	 * bound was worked out; the tile is then empty.
	 */
	std::string error;
};

/**
 * What a tile is run with besides its place.
 */
struct TileView {
	/**
	 * The frame's camera's eye, which `eye(step)` and `eye_band` read.
	 */
	math::Vector eye;
	/**
	 * The tile's tolerance, which `tolerance` reads: a power of two in
	 * metres, how far the tile may move its surfaces by what it leaves
	 * out or simplifies.
	 */
	double tolerance;
};

/**
 * Run one tile of a scene's tiles blocks and return its shapes, or the
 * first error.
 *
 * The block's body runs from its snapshot (TileSnapshot) with one more
 * binding, `tile`, the list [i, j, k] of the tile's index, and every
 * shape it emits is moved by the index times the block's step. The tile
 * reads the snapshot's bindings without copying them, and a `let` of a
 * top-level name binds it in the tile's own top level, so tiles are run in
 * any order, on any thread, each alone. Its objects are cut and
 * compiled as a load does; its leaves name the snapshot's materials.
 * `eye(step)` in it snaps the eye given, and each step read is noted
 * among its reads (NotedReads::eyeSteps). `tolerance` in it, and in the
 * shapes, functions and surfaces it calls, is the view's tolerance, and a
 * read of it is noted (NotedReads::tolerance).
 *
 * @param scene The scene the block is of.
 * @param place The block and the tile.
 * @param view The frame's eye and the tile's tolerance.
 */
TileContent evaluatedTile(const Scene& scene, const TilePlace& place, const TileView& view);

/**
 * Return whether a tiles block states a bound for its tiles (`bound`).
 *
 * @param block The block.
 */
bool boundedBlock(const TileBlock& block);

/**
 * Work out one tile's bound from its block's `bound` (TileBound), which
 * the block states (boundedBlock()).
 *
 * The bound runs as the tile's body does, from the snapshot, with
 * `tile`, `tile_origin` and `tile_step`, before the body and without
 * it. It gives 2 numbers, `[low, high]`, else the error is `a tile's
 * bound is 2 numbers, [low, high]`; it may not read the eye
 * (`a tile's bound may not read eye or eye_band`). `tolerance` in it is
 * the tolerance given, the finest any tile gets, so the bound holds at
 * every level.
 *
 * @param scene The scene the block is of.
 * @param place The block and the tile.
 * @param tolerance The tolerance the bound reads.
 */
TileBound evaluatedBound(const Scene& scene, const TilePlace& place, double tolerance);

/**
 * Return a camera's eye snapped to a grid of a step: the middle of the
 * grid's cell, step metres wide along each axis, that holds the eye, as
 * `eye(step)` gives it.
 *
 * @param eye The eye.
 * @param step The grid's step, above 0.
 */
math::Vector snappedEye(const math::Vector& eye, double step);

/**
 * Return the band a noted read of `eye_band` gives a tile for an eye:
 * how many of its radii the distance from its point to the eye, snapped
 * to its step, reaches.
 *
 * The point is noted in the tile's own space and moved here by the
 * tile's corner.
 *
 * @param band The read.
 * @param eye The camera's eye.
 * @param corner The tile's corner in the world, its `tile_origin`.
 */
std::size_t bandOfRead(const BandRead& band, const math::Vector& eye, const math::Vector& corner);

/**
 * Return reads that note nothing.
 */
NotedReads noReads();

/**
 * Return whether a band read comes before another, by step, then point,
 * then radii, so reads can be kept in sets.
 *
 * @param a The first read.
 * @param b The second read.
 */
bool operator<(const BandRead& a, const BandRead& b);

/**
 * Return whether reads come before others, by names, then eye steps,
 * then bands, then tolerance, so equal reads can be kept once.
 *
 * @param a The first reads.
 * @param b The second reads.
 */
bool operator<(const NotedReads& a, const NotedReads& b);

/**
 * Return where a tiles block stands in its file.
 *
 * @param block The block.
 */
const Location& tileBlockLocation(const TileBlock& block);

/**
 * Return how many of some rising radii the distance from a point to a
 * snapped eye reaches, in x and y for a point of 2 numbers and in x, y
 * and z for 3.
 *
 * @param point The point.
 * @param radii The radii, rising.
 * @param snapped The snapped eye.
 */
std::size_t bandIndex(const std::vector<double>& point, const std::vector<double>& radii, const math::Vector& snapped);

/**
 * Run a `tiles` block, keeping it to run its tiles later
 * (evaluatedTile()).
 *
 * It checks the body, reads the step and the bounds, and adds the block
 * with a snapshot of where it stands to the scene's tiles.
 *
 * @param evaluator The evaluator.
 * @param tiles The tiles statement.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 */
void runTiles(Evaluator& evaluator, const Statement& tiles, const Context& context);

}
