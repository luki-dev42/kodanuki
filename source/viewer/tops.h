#pragma once

#include "plugins/geometry/tree/tree.h"
#include "sdf/scene.h"

#include <array>
#include <cstdint>
#include <vector>

namespace kodanuki::viewer {

/**
 * The highest point anything may reach over each column of a square
 * grid over the region's x and y (world z), and its max pyramid, for
 * the GPU's walk to skip the air above everything.
 *
 * Conservative: every scene object's box, every held tile's objects'
 * boxes, and the tiles block's top over every tile not run yet (and a
 * column about it) raise their columns; a column nothing stands in
 * holds -1e30.
 */
struct Tops {
	/**
	 * The grid's corner, x and y.
	 */
	std::array<double, 2> lower;
	/**
	 * A column's side.
	 */
	double cell;
	/**
	 * How many columns a side the finest level has.
	 */
	int size;
	/**
	 * How many levels the pyramid has, each half as many columns a side
	 * as the one before, down to one.
	 */
	int levels;
	/**
	 * The levels' columns, finest first, x fastest; each column of a
	 * level the highest of the four below it.
	 */
	std::vector<float> pyramid;
	/**
	 * What the tree held when the grid was made: the tiles run, the held
	 * tiles and kept bounds, the slots.
	 */
	std::array<std::uint64_t, 3> key;
};

/**
 * Return tops that hold no grid, which the GPU's walk reads as none.
 */
Tops noTops();

/**
 * Return whether the tree's held tiles or slots changed since the tops
 * were made; under the tree's lock, since builders place tiles.
 *
 * @param tops The tops.
 * @param tree The tree.
 */
bool topsChanged(const Tops& tops, const Tree& tree);

/**
 * Return the tops of a tree with 1024 columns a side over its region;
 * under the tree's lock, since builders place tiles.
 *
 * @param tree The tree.
 * @param scene The scene, whose tiles blocks the tiles not run come
 * from.
 */
Tops madeTops(const Tree& tree, const Scene& scene);

}
