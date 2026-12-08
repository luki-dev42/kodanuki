#pragma once

#include "sdf/scene.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * Return a count of numbers as floats: a number spread over all of them,
 * or a list of that many numbers.
 *
 * @param value The value.
 * @param count How many.
 * @param location Where it stands, for errors.
 */
std::vector<float> floats(const Value& value, std::size_t count, const Location& location);

/**
 * Return a number known when the scene loads as a float.
 *
 * @param value The value.
 * @param location Where it stands, for errors.
 */
float floatOf(const Value& value, const Location& location);

/**
 * Return whether a built-in makes a material: matte, plastic, metal or
 * glass.
 *
 * @param builtin The built-in.
 */
bool makesMaterial(Builtin builtin);

/**
 * Return a material made by a call of matte, plastic, metal or glass,
 * added to the scene's materials.
 *
 * Its albedo, a colour or a ramp of a pattern, comes from the first
 * argument (none for glass), and its named arguments set its fields.
 *
 * @param evaluator The evaluator.
 * @param call The call and its arguments.
 */
Value madeMaterial(Evaluator& evaluator, const Call& call);

/**
 * Return `world(pattern)`: the pattern read in world space.
 *
 * @param call The call and its arguments.
 */
Value worldPattern(const Call& call);

/**
 * Return the material a `portal(...)` makes, added to the scene's
 * materials with its portal (Looks::portals): a file in quotes first,
 * written there or held by a name or a record's field, its name ending
 * in `.sdf`, or none for the world the portal stands in, then the fields `at`,
 * `turn` and `scale` (portalExit()). It is a white matte to whatever
 * follows no portals.
 *
 * @param evaluator The evaluator.
 * @param call The call and its arguments.
 */
Value madePortal(Evaluator& evaluator, const Call& call);

/**
 * Return `ramp(pattern, colours...)`: the pattern with the colours it
 * ramps through.
 *
 * @param call The call and its arguments.
 */
Value rampPattern(const Call& call);

/**
 * Return whether a `coat(...)` makes a coat, an effect and a mask or a
 * bump alone, rather than naming one made before.
 *
 * @param call The call of coat.
 */
bool makesCoat(const Expression& call);

/**
 * Return the coat a `coat(...)` makes (added to the scene's coats) or
 * names.
 *
 * @param evaluator The evaluator.
 * @param call The call of coat.
 */
Value coatValue(Evaluator& evaluator, const Expression& call);

/**
 * Return a context with a coat (coatValue()) applied innermost.
 *
 * @param evaluator The evaluator.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 * @param modifier The call of coat.
 */
Context coated(Evaluator& evaluator, const Context& context, const Expression& modifier);

/**
 * Return the default grey material, made and added to the scene's
 * materials the first time it is asked for.
 *
 * @param evaluator The evaluator.
 */
std::uint32_t defaultMaterial(Evaluator& evaluator);

}
