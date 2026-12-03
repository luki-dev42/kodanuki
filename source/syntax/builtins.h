#pragma once

#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <cstddef>
#include <vector>

namespace kodanuki {

/**
 * A stop of a list of stops, `[time, values...]`, read by `linear` and
 * `smooth`.
 */
struct TimedStop {
	/**
	 * Where the stop is.
	 */
	double time;
	/**
	 * What holds there.
	 */
	std::vector<double> values;
};

/**
 * Return the point of the Catmull-Rom curve through a list of stops,
 * as `smooth` reads it, a share of the way from one stop to the next:
 * the slope at a stop is taken from the stops either side, at an end
 * from the one stop beside it.
 *
 * @param stops The stops, their times rising.
 * @param at The stop before the point; another stop follows it.
 * @param share How far from that stop to the next, from 0 to 1.
 */
std::vector<double> hermiteValues(const std::vector<TimedStop>& stops, std::size_t at, double share);

/**
 * Return `append(list, value)` or `join(list, lists...)`: the list with
 * the value or the lists' elements added at its end.
 *
 * @param call The call and its arguments.
 */
Value grownCall(const Call& call);

/**
 * Return a number known when the scene loads, failing for any other
 * value.
 *
 * @param value The value.
 * @param location Where it stands, for errors.
 */
double knownOf(const Value& value, const Location& location);

/**
 * Return a list of known numbers, or the number alone where there is
 * one.
 *
 * @param numbers The numbers.
 */
Value numbersValue(const std::vector<double>& numbers);

/**
 * Return `linear(stops, t)` or `smooth(stops, t)`: the values of a list
 * of stops at t.
 *
 * The stops are blended straight or along a Catmull-Rom curve
 * (hermiteValues()); a t in a register compiles the curve into the
 * surface.
 *
 * @param evaluator The evaluator.
 * @param call The call and its arguments.
 * @param smooth Whether the curve is smooth.
 */
Value stopsValue(Evaluator& evaluator, const Call& call, bool smooth);

/**
 * Return an argument known when the scene loads, failing as `name is
 * known only when the scene loads` for a number in a register.
 *
 * @param value The argument.
 * @param call The call, for errors.
 */
double loadedNumber(const Value& value, const Call& call);

/**
 * Return the numbers of an argument known when the scene loads
 * (loadedNumber()): a number alone or the elements of a list.
 *
 * @param value The argument.
 * @param call The call, for errors.
 */
std::vector<double> loadedNumbers(const Value& value, const Call& call);

/**
 * Return `hash(a, ...)`: a number in [0, 1) mixed from every number of
 * the arguments in turn.
 *
 * @param call The call and its arguments.
 */
Value hashValue(const Call& call);

/**
 * Return `noise(q)`: value noise in [-1, 1] at a point of 2 or 3
 * numbers.
 *
 * @param call The call and its arguments.
 */
Value noiseValue(const Call& call);

/**
 * Return `fbm(q, octaves)`: octaves of noise, each of twice the
 * frequency and half the height of the one before, divided by the sum of
 * the heights.
 *
 * @param call The call and its arguments.
 */
Value fbmValue(const Call& call);

/**
 * Return `eye(step)`: the camera's eye snapped to a grid of a step
 * (snappedEye()); a tile notes the step among its reads.
 *
 * @param evaluator The evaluator.
 * @param call The call and its arguments.
 */
Value eyeValue(Evaluator& evaluator, const Call& call);

/**
 * Return `eye_band(point, radii, step)`: how many of the rising radii
 * the distance from the point to the snapped eye reaches.
 *
 * A tile notes the read among its reads.
 *
 * @param evaluator The evaluator.
 * @param call The call and its arguments.
 */
Value bandValue(Evaluator& evaluator, const Call& call);

/**
 * Return whether a `let` grows the list it binds, as `let a = append(a,
 * x);` does, so the list may be taken rather than copied.
 *
 * @param statement The statement.
 */
bool growsItself(const Statement& statement);

/**
 * Return the list a `let` that grows itself (growsItself()) binds: the
 * bound list, taken where it can be, with the values added.
 *
 * @param evaluator The evaluator.
 * @param call The call of append or join.
 */
Value grownItself(Evaluator& evaluator, const Expression& call);

}
