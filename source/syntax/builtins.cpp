#include "syntax/builtins.h"

#include "math/random.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/operation.h"
#include "syntax/parser.h"
#include "syntax/scope.h"
#include "syntax/tiling.h"
#include "syntax/value.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace kodanuki {

static Value appendedList(Value list, const std::vector<Value>& added, const Location& location) {
	if (added.size() != 1) {
		fail(location, "append takes 2 arguments");
		return numberValue(0);
	}
	if (list.kind != ValueKind::List) {
		fail(location, "append takes a list and a value");
		return numberValue(0);
	}
	if (!list.items.empty() && !matchingRecords(list.items[0], added[0], location)) {
		return numberValue(0);
	}
	list.items.push_back(added[0]);
	return list;
}

static bool joinable(const Value& list, const Value& more, const Location& location) {
	if (more.kind != ValueKind::List) {
		fail(location, "join takes lists");
		return false;
	}
	return list.items.empty() || more.items.empty() || matchingRecords(list.items[0], more.items[0], location);
}

static Value joinedList(Value list, const std::vector<Value>& added, const Location& location) {
	if (list.kind != ValueKind::List) {
		fail(location, "join takes lists");
		return numberValue(0);
	}
	for (const Value& more : added) {
		if (!joinable(list, more, location)) {
			return numberValue(0);
		}
		list.items.insert(list.items.end(), more.items.begin(), more.items.end());
	}
	return list;
}

static Value grownList(const Expression& call, Value list, const std::vector<Value>& added) {
	if (call.builtin == Builtin::Append) {
		return appendedList(std::move(list), added, call.location);
	}
	return joinedList(std::move(list), added, call.location);
}

Value grownCall(const Call& call) {
	const std::vector<Value>& positional = call.arguments.positional;
	if (positional.empty() || !call.arguments.named.empty()) {
		fail(call.expression.location, call.expression.builtin == Builtin::Append ? "append takes 2 arguments" : "join takes lists");
		return numberValue(0);
	}
	const std::vector<Value> added(positional.begin() + 1, positional.end());
	return grownList(call.expression, positional[0], added);
}

double knownOf(const Value& value, const Location& location) {
	expectNumber(value, location);
	if (value.slot >= 0) {
		fail(location, "expected a number known when the scene loads");
	}
	return value.number;
}

static bool shapedStop(const Value& stop, const std::vector<TimedStop>& read) {
	const bool listed = stop.kind == ValueKind::List && stop.items.size() >= 2;
	return listed && (read.empty() || stop.items.size() == read[0].values.size() + 1);
}

static TimedStop timedStop(const Value& stop, const Location& location) {
	std::vector<double> numbers;
	for (const Value& item : stop.items) {
		numbers.push_back(knownOf(item, location));
	}
	return TimedStop {
		.time   = numbers[0],
		.values = std::vector<double>(numbers.begin() + 1, numbers.end()),
	};
}

static std::vector<TimedStop> timedStops(const Value& stops, const Location& location) {
	if (stops.kind != ValueKind::List || stops.items.empty()) {
		fail(location, "the stops are a list of [time, values...]");
		return {};
	}
	std::vector<TimedStop> read;
	for (const Value& stop : stops.items) {
		if (!shapedStop(stop, read)) {
			fail(location, "a stop is [time, values...], as long as the first");
			return {};
		}
		read.push_back(timedStop(stop, location));
		if (read.size() > 1 && read.back().time < read[read.size() - 2].time) {
			fail(location, "the stops' times rise");
			return {};
		}
	}
	return read;
}

static std::size_t stopAtOrBefore(const std::vector<TimedStop>& stops, double t) {
	std::size_t at = 0;
	while (at + 1 < stops.size() && stops[at + 1].time <= t) {
		at += 1;
	}
	return at;
}

static std::vector<double> blendedValues(const std::vector<double>& a, const std::vector<double>& b, double share) {
	std::vector<double> blended;
	for (std::size_t i = 0; i < a.size(); ++i) {
		blended.push_back(a[i] + (b[i] - a[i]) * share);
	}
	return blended;
}

static bool inCurve(const std::vector<TimedStop>& stops, std::size_t from, std::size_t to) {
	return to < stops.size() && stops[from].time != stops[to].time;
}

static std::vector<double> slopeBetween(const TimedStop& a, const TimedStop& b) {
	std::vector<double> slope;
	for (std::size_t i = 0; i < a.values.size(); ++i) {
		slope.push_back((b.values[i] - a.values[i]) / (b.time - a.time));
	}
	return slope;
}

static std::vector<double> slopeAt(const std::vector<TimedStop>& stops, std::size_t at) {
	const bool before      = at > 0 && inCurve(stops, at, at - 1);
	const bool after       = inCurve(stops, at, at + 1);
	const TimedStop& first = before ? stops[at - 1] : stops[at];
	const TimedStop& last  = after ? stops[at + 1] : stops[at];
	if (!before && !after) {
		return std::vector<double>(stops[at].values.size(), 0.0);
	}
	return slopeBetween(first, last);
}

std::vector<double> hermiteValues(const std::vector<TimedStop>& stops, std::size_t at, double share) {
	const double s                 = share;
	const double span              = stops[at + 1].time - stops[at].time;
	const double weights[4]        = { 2 * s * s * s - 3 * s * s + 1, (s * s * s - 2 * s * s + s) * span, -2 * s * s * s + 3 * s * s, (s * s * s - s * s) * span };
	const std::vector<double> from = slopeAt(stops, at);
	const std::vector<double> to   = slopeAt(stops, at + 1);
	std::vector<double> values;
	for (std::size_t i = 0; i < from.size(); ++i) {
		values.push_back(weights[0] * stops[at].values[i] + weights[1] * from[i] + weights[2] * stops[at + 1].values[i] + weights[3] * to[i]);
	}
	return values;
}

static std::vector<double> stopsAt(const std::vector<TimedStop>& stops, double t, bool smooth) {
	const std::size_t at = stopAtOrBefore(stops, t);
	if (t <= stops[at].time || at + 1 == stops.size()) {
		return stops[at].values;
	}
	const double share = (t - stops[at].time) / (stops[at + 1].time - stops[at].time);
	return smooth ? hermiteValues(stops, at, share) : blendedValues(stops[at].values, stops[at + 1].values, share);
}

Value numbersValue(const std::vector<double>& numbers) {
	if (numbers.size() == 1) {
		return numberValue(numbers[0]);
	}
	std::vector<Value> items;
	items.reserve(numbers.size());
	for (const double number : numbers) {
		items.push_back(numberValue(number));
	}
	return listValue(std::move(items));
}

struct CompiledCurve {
	const std::vector<TimedStop>& stops;
	const Value& t;
	bool smooth;
	Location location;
};

static Value stopShare(Evaluator& evaluator, const CompiledCurve& curve, std::size_t at) {
	const TimedStop& from = curve.stops[at];
	const TimedStop& to   = curve.stops[at + 1];
	if (from.time == to.time) {
		return applied(evaluator, Opcode::LessEqual, numberValue(from.time), curve.t, curve.location);
	}
	const Value since = applied(evaluator, Opcode::Subtract, curve.t, numberValue(from.time), curve.location);
	const Value share = applied(evaluator, Opcode::Divide, since, numberValue(to.time - from.time), curve.location);
	return applied(evaluator, Opcode::Minimum, applied(evaluator, Opcode::Maximum, share, numberValue(0), curve.location), numberValue(1), curve.location);
}

static Value scaledStop(const std::vector<double>& a, const std::vector<double>& b, double scale) {
	std::vector<double> scaled;
	for (std::size_t i = 0; i < b.size(); ++i) {
		scaled.push_back((b[i] - a[i]) * scale);
	}
	return numbersValue(scaled);
}

static Value hermiteRise(Evaluator& evaluator, const CompiledCurve& curve, std::size_t at, const Value& s) {
	const std::vector<TimedStop>& stops = curve.stops;
	const Location& location            = curve.location;
	const double span                   = stops[at + 1].time - stops[at].time;
	const std::vector<double> flat      = std::vector<double>(stops[at].values.size(), 0.0);
	const Value squared                 = applied(evaluator, Opcode::Multiply, s, s, location);
	const Value less                    = applied(evaluator, Opcode::Subtract, s, numberValue(1), location);
	const Value rise                    = applied(evaluator, Opcode::Subtract, numberValue(3), applied(evaluator, Opcode::Multiply, numberValue(2), s, location), location);
	const Value toward                  = applied(evaluator, Opcode::Multiply, scaledStop(stops[at].values, stops[at + 1].values, 1), applied(evaluator, Opcode::Multiply, squared, rise, location), location);
	const Value leaving                 = applied(evaluator, Opcode::Multiply, scaledStop(flat, slopeAt(stops, at), span), applied(evaluator, Opcode::Multiply, s, applied(evaluator, Opcode::Multiply, less, less, location), location), location);
	const Value arriving                = applied(evaluator, Opcode::Multiply, scaledStop(flat, slopeAt(stops, at + 1), span), applied(evaluator, Opcode::Multiply, squared, less, location), location);
	return applied(evaluator, Opcode::Add, applied(evaluator, Opcode::Add, toward, leaving, location), arriving, location);
}

static Value stopRise(Evaluator& evaluator, const CompiledCurve& curve, std::size_t at) {
	const Value share = stopShare(evaluator, curve, at);
	if (curve.smooth && curve.stops[at].time != curve.stops[at + 1].time) {
		return hermiteRise(evaluator, curve, at, share);
	}
	return applied(evaluator, Opcode::Multiply, scaledStop(curve.stops[at].values, curve.stops[at + 1].values, 1), share, curve.location);
}

static Value compiledStops(Evaluator& evaluator, const CompiledCurve& curve) {
	Value sum = numbersValue(curve.stops[0].values);
	for (std::size_t at = 0; at + 1 < curve.stops.size(); ++at) {
		sum = applied(evaluator, Opcode::Add, sum, stopRise(evaluator, curve, at), curve.location);
	}
	return sum;
}

Value stopsValue(Evaluator& evaluator, const Call& call, bool smooth) {
	expectCount(call, 2);
	if (failed()) {
		return numberValue(0);
	}
	const std::vector<TimedStop> stops = timedStops(call.arguments.positional[0], call.expression.location);
	const Value& t                     = call.arguments.positional[1];
	if (!failed() && t.kind == ValueKind::Number && t.slot >= 0) {
		const CompiledCurve curve = {
			.stops    = stops,
			.t        = t,
			.smooth   = smooth,
			.location = call.expression.location,
		};

		return compiledStops(evaluator, curve);
	}
	const double at = knownOf(t, call.expression.location);
	if (failed()) {
		return numberValue(0);
	}
	return numbersValue(stopsAt(stops, at, smooth));
}

double loadedNumber(const Value& value, const Call& call) {
	if (value.kind == ValueKind::Number && value.slot >= 0) {
		fail(call.expression.location, call.expression.text + " is known only when the scene loads");
	}
	expectNumber(value, call.expression.location);
	return value.number;
}

std::vector<double> loadedNumbers(const Value& value, const Call& call) {
	if (value.kind != ValueKind::List) {
		return { loadedNumber(value, call) };
	}
	std::vector<double> numbers;
	for (const Value& item : value.items) {
		numbers.push_back(loadedNumber(item, call));
	}
	return numbers;
}

static std::uint64_t hashedWith(std::uint64_t hash, double number) {
	const std::uint64_t bits = number == 0 ? 0 : std::bit_cast<std::uint64_t>(number);
	return math::mixedBits(hash ^ bits);
}

Value hashValue(const Call& call) {
	if (call.arguments.positional.empty() || !call.arguments.named.empty()) {
		fail(call.expression.location, "hash takes numbers and vectors");
		return numberValue(0);
	}
	std::uint64_t hash = 0;
	for (const Value& argument : call.arguments.positional) {
		for (const double number : loadedNumbers(argument, call)) {
			hash = hashedWith(hash, number);
		}
	}
	return numberValue(failed() ? 0 : math::unitOf(hash));
}

struct NoiseCell {
	std::vector<double> corner;
	std::vector<double> fade;
	std::uint64_t seed;
};

static double quinticFade(double t) {
	return t * t * t * (t * (t * 6 - 15) + 10);
}

static double cornerNoise(const NoiseCell& cell, std::size_t corner) {
	std::uint64_t hash = cell.seed;
	double weight      = 1;
	for (std::size_t i = 0; i < cell.corner.size(); ++i) {
		const bool upper = ((corner >> i) & 1) != 0;
		hash             = hashedWith(hash, cell.corner[i] + (upper ? 1 : 0));
		weight *= upper ? cell.fade[i] : 1 - cell.fade[i];
	}
	return weight * (2 * math::unitOf(hash) - 1);
}

static double latticeNoise(const std::vector<double>& p, std::uint64_t seed) {
	NoiseCell cell = {
		.corner = {},
		.fade   = {},
		.seed   = seed,
	};

	for (const double x : p) {
		const double corner = std::floor(x);
		cell.corner.push_back(corner);
		cell.fade.push_back(quinticFade(x - corner));
	}
	double sum = 0;
	for (std::size_t corner = 0; corner < (std::size_t(1) << p.size()); ++corner) {
		sum += cornerNoise(cell, corner);
	}
	return sum;
}

static double fractalNoise(const std::vector<double>& p, std::size_t octaves) {
	std::vector<double> q = p;
	double sum            = 0;
	double amplitude      = 1;
	double total          = 0;
	for (std::size_t octave = 0; octave < octaves; ++octave) {
		sum += amplitude * latticeNoise(q, octave);
		total += amplitude;
		amplitude *= 0.5;
		for (double& x : q) {
			x *= 2;
		}
	}
	return sum / total;
}

static std::vector<double> noisePoint(const Call& call) {
	const std::vector<double> p = loadedNumbers(positional(call, 0), call);
	if (!failed() && p.size() != 2 && p.size() != 3) {
		fail(call.expression.location, call.expression.text + " takes a vector of 2 or 3 numbers");
	}
	return p;
}

Value noiseValue(const Call& call) {
	expectCount(call, 1);
	const std::vector<double> p = noisePoint(call);
	return numberValue(failed() ? 0 : latticeNoise(p, 0));
}

static std::size_t octaveCount(const Call& call) {
	const double octaves = loadedNumber(positional(call, 1), call);
	if (!failed() && (octaves < 1 || octaves != std::floor(octaves))) {
		fail(call.expression.location, "fbm's octaves are a whole number of 1 or more");
	}
	return failed() ? 0 : std::size_t(octaves);
}

Value fbmValue(const Call& call) {
	expectCount(call, 2);
	const std::vector<double> p = noisePoint(call);
	const std::size_t octaves   = octaveCount(call);
	return numberValue(failed() ? 0 : fractalNoise(p, octaves));
}

static double eyeStep(const Call& call) {
	expectCount(call, 1);
	const double step = loadedNumber(positional(call, 0), call);
	if (!failed() && !(step > 0 && std::isfinite(step))) {
		fail(call.expression.location, "eye's step is a number above 0");
	}
	return step;
}

Value eyeValue(Evaluator& evaluator, const Call& call) {
	if (evaluator.compiler) {
		fail(call.expression.location, "eye is not known in a surface");
		return numberValue(0);
	}
	const double step = eyeStep(call);
	if (!failed() && !evaluator.eye) {
		fail(call.expression.location, "eye reads the camera, and no camera block comes before it");
	}
	if (failed()) {
		return numberValue(0);
	}
	if (evaluator.tiled) {
		evaluator.reads.eyeSteps.insert(step);
	}
	const math::Vector snapped = snappedEye(*evaluator.eye, step);
	return numbersValue({ snapped.x, snapped.y, snapped.z });
}

static std::vector<double> pointInTile(const Evaluator& evaluator, std::vector<double> point) {
	const Value* corner = readInScope(evaluator.tile, "tile_origin");
	for (std::size_t axis = 0; corner && axis < point.size(); ++axis) {
		point[axis] -= corner->items[axis].number;
	}
	return point;
}

static bool risingNumbers(const std::vector<double>& numbers) {
	for (std::size_t i = 1; i < numbers.size(); ++i) {
		if (!(numbers[i] > numbers[i - 1])) {
			return false;
		}
	}
	return true;
}

Value bandValue(Evaluator& evaluator, const Call& call) {
	if (evaluator.compiler) {
		fail(call.expression.location, "eye_band is not known in a surface");
		return numberValue(0);
	}
	expectCount(call, 3);
	if (failed()) {
		return numberValue(0);
	}
	const std::vector<double> point = loadedNumbers(positional(call, 0), call);
	const std::vector<double> radii = loadedNumbers(positional(call, 1), call);
	const double step               = loadedNumber(positional(call, 2), call);
	if (!failed() && (point.size() < 2 || point.size() > 3 || positional(call, 1).kind != ValueKind::List || !risingNumbers(radii) || !(step > 0 && std::isfinite(step)))) {
		fail(call.expression.location, "eye_band takes a point of 2 or 3 numbers, a list of rising radii and a step above 0");
	}
	if (!failed() && !evaluator.eye) {
		fail(call.expression.location, "eye_band reads the camera, and no camera block comes before it");
	}
	if (failed()) {
		return numberValue(0);
	}
	if (evaluator.tiled) {
		const BandRead band = {
			.step  = step,
			.point = pointInTile(evaluator, point),
			.radii = radii,
		};

		evaluator.reads.bands.insert(band);
	}
	return numberValue(double(bandIndex(point, radii, snappedEye(*evaluator.eye, step))));
}

bool growsItself(const Statement& statement) {
	const Expression& call = statement.expressions[0];
	if (call.kind != ExpressionKind::Call || call.items.empty() || call.items[0].kind != ExpressionKind::Name) {
		return false;
	}
	return (call.builtin == Builtin::Append || call.builtin == Builtin::Join) && call.items[0].text == statement.text && unnamedItems(call);
}

static std::vector<Value> addedArguments(Evaluator& evaluator, const Expression& call) {
	std::vector<Value> added;
	for (std::size_t i = 1; i < call.items.size(); ++i) {
		added.push_back(evaluateExpression(evaluator, call.items[i]));
	}
	return added;
}

static Value takenList(Evaluator& evaluator, const Expression& name) {
	Value* bound = boundPlace(evaluator, name.text);
	if (bound && bound == namedPlace(evaluator, name.text) && bound->kind == ValueKind::List) {
		return std::move(*bound);
	}
	return evaluateExpression(evaluator, name);
}

Value grownItself(Evaluator& evaluator, const Expression& call) {
	const std::vector<Value> added = addedArguments(evaluator, call);
	if (failed()) {
		return numberValue(0);
	}
	return grownList(call, takenList(evaluator, call.items[0]), added);
}

}
