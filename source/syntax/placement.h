#pragma once

#include "sdf/scene.h"
#include "syntax/evaluator.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * An affine map: a linear part and an offset.
 */
struct Affine {
	/**
	 * The linear part, by rows.
	 */
	double linear[3][3];
	/**
	 * The offset added after the linear part.
	 */
	double offset[3];
};

/**
 * Return a context with an affine map applied inside its placement.
 *
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 * @param affine The map.
 */
Context composed(const Context& context, const Affine& affine);

/**
 * Return a vector of three numbers: a number spread over all three, or a
 * list of three.
 *
 * @param value The value.
 * @param location Where it stands, for errors.
 */
std::vector<double> vector3(const Value& value, const Location& location);

/**
 * Return the affine map that moves by a vector.
 *
 * @param t The vector, three numbers.
 */
Affine translation(const std::vector<double>& t);

/**
 * Return the bit of a group, naming the group anew where the looks do
 * not name it yet; a scene names at most 64 groups.
 *
 * @param looks The looks, whose groups are named (rule 46).
 * @param name The group's name.
 * @param location Where it stands, for errors.
 */
std::uint64_t groupBit(Looks& looks, const std::string& name, const Location& location);

/**
 * Return a context with a modifier applied: at, turn, scale, paint,
 * coat, rule or group.
 *
 * @param evaluator The evaluator.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 * @param modifier The call of the modifier.
 */
Context modified(Evaluator& evaluator, const Context& context, const Expression& modifier);

/**
 * Return the placement of a leaf in a context: the inverse of its linear
 * part, its origin and its stretch.
 *
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 */
Placement placementOf(const Context& context);

}
