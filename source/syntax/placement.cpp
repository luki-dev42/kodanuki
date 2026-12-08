#include "syntax/placement.h"

#include "syntax/builtins.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/looks.h"
#include "syntax/parser.h"
#include "syntax/settings.h"
#include "syntax/statements.h"
#include "syntax/value.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kodanuki {

static void multiply(const double a[3][3], const double b[3][3], double out[3][3]) {
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			out[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
		}
	}
}

Context composed(const Context& context, const Affine& affine) {
	Context out = context;
	multiply(context.linear, affine.linear, out.linear);
	for (int i = 0; i < 3; ++i) {
		const double* row = context.linear[i];
		out.origin[i]     = context.origin[i] + row[0] * affine.offset[0] + row[1] * affine.offset[1] + row[2] * affine.offset[2];
	}
	return out;
}

std::vector<double> vector3(const Value& value, const Location& location) {
	floats(value, 3, location);
	if (failed()) {
		return { 0, 0, 0 };
	}
	if (value.kind == ValueKind::Number) {
		return { value.number, value.number, value.number };
	}
	return { value.items[0].number, value.items[1].number, value.items[2].number };
}

static std::vector<double> namedAxis(const Value& value, const Location& location) {
	const std::string& word = wordOf(value);
	const std::size_t index = std::string("xyz").find(word);
	if (word.size() != 1 || index == std::string::npos) {
		fail(location, "an axis is x, y, z or a vector");
		return { 0, 0, 1 };
	}
	std::vector<double> axis = { 0, 0, 0 };
	axis[index]              = 1;
	return axis;
}

static std::vector<double> axisOf(const Value& value, const Location& location) {
	if (value.kind == ValueKind::Word) {
		return namedAxis(value, location);
	}
	const std::vector<double> axis = vector3(value, location);
	const double length            = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (length == 0) {
		fail(location, "an axis must not be zero");
		return { 0, 0, 1 };
	}
	return { axis[0] / length, axis[1] / length, axis[2] / length };
}

Affine translation(const std::vector<double>& t) {
	return Affine {
		.linear = {
			{ 1, 0, 0 },
			{ 0, 1, 0 },
			{ 0, 0, 1 },
		},

		.offset = { t[0], t[1], t[2] },
	};
}

static Affine rotation(const std::vector<double>& k, double angle) {
	const double c = std::cos(angle);
	const double s = std::sin(angle);
	const double v = 1 - c;

	return Affine {
		.linear = {
			{ c + k[0] * k[0] * v, k[0] * k[1] * v - k[2] * s, k[0] * k[2] * v + k[1] * s },
			{ k[1] * k[0] * v + k[2] * s, c + k[1] * k[1] * v, k[1] * k[2] * v - k[0] * s },
			{ k[2] * k[0] * v - k[1] * s, k[2] * k[1] * v + k[0] * s, c + k[2] * k[2] * v },
		},

		.offset = { 0, 0, 0 },
	};
}

static Context scaled(const Context& context, const std::vector<double>& s, const Location& location) {
	if (s[0] == 0 || s[1] == 0 || s[2] == 0) {
		fail(location, "a scale must not be zero");
		return context;
	}

	const Affine stretched = {
		.linear = {
			{ s[0], 0, 0 },
			{ 0, s[1], 0 },
			{ 0, 0, s[2] },
		},

		.offset = { 0, 0, 0 },
	};

	Context out = composed(context, stretched);
	out.stretch *= std::min({ std::abs(s[0]), std::abs(s[1]), std::abs(s[2]) });
	return out;
}

static Context painted(const Context& context, const Call& call) {
	expectCount(call, 1);
	if (failed()) {
		return context;
	}
	const Value& material = call.arguments.positional[0];
	if (material.kind != ValueKind::Material) {
		fail(call.expression.location, "paint takes a material");
		return context;
	}
	Context out  = context;
	out.material = std::int32_t(material.material);
	return out;
}

static Context turned(const Context& context, const Call& call) {
	expectCount(call, 2);
	if (failed()) {
		return context;
	}
	const std::vector<double> axis = axisOf(call.arguments.positional[0], call.expression.location);
	return composed(context, rotation(axis, floatOf(call.arguments.positional[1], call.expression.location)));
}

static Affine exitTurn(const Value& value, const Location& location) {
	if (value.kind != ValueKind::List || value.items.size() != 2) {
		fail(location, "a portal's turn is [axis, angle]");
		return translation({ 0, 0, 0 });
	}
	return rotation(axisOf(value.items[0], location), knownOf(value.items[1], location));
}

static void checkExitFields(const Call& call) {
	for (const auto& [name, value] : call.arguments.named) {
		if (name != "at" && name != "turn" && name != "scale") {
			fail(call.expression.location, "a portal has no field '" + name + "'");
		}
	}
}

static Value exitField(const Call& call, const std::string& name, double otherwise) {
	const auto found = call.arguments.named.find(name);
	return found == call.arguments.named.end() ? numberValue(otherwise) : found->second;
}

Affine portalExit(const Call& call) {
	const Location& location = call.expression.location;
	checkExitFields(call);
	const std::vector<double> at = vector3(exitField(call, "at", 0), location);
	const double scale           = knownOf(exitField(call, "scale", 1), location);
	Affine exit                  = call.arguments.named.contains("turn") ? exitTurn(call.arguments.named.at("turn"), location) : translation({ 0, 0, 0 });
	if (scale == 0) {
		fail(location, "a scale must not be zero");
	}
	for (int i = 0; i < 3; ++i) {
		exit.offset[i] = at[i];
		for (int j = 0; j < 3; ++j) {
			exit.linear[i][j] *= scale;
		}
	}
	return exit;
}

bool scaledEvenly(const Context& context) {
	const double square = context.stretch * context.stretch;
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			const double dot = context.linear[0][i] * context.linear[0][j] + context.linear[1][i] * context.linear[1][j] + context.linear[2][i] * context.linear[2][j];
			if (std::abs(dot - (i == j ? square : 0)) > 1e-9 * square) {
				return false;
			}
		}
	}
	return true;
}

std::uint64_t groupBit(Looks& looks, const std::string& name, const Location& location) {
	const auto found = std::find(looks.groups.begin(), looks.groups.end(), name);
	if (found != looks.groups.end()) {
		return std::uint64_t(1) << (found - looks.groups.begin());
	}
	if (looks.groups.size() >= mostGroups) {
		fail(location, "a scene names at most 64 groups");
		return 0;
	}
	looks.groups.push_back(name);
	return std::uint64_t(1) << (looks.groups.size() - 1);
}

static std::uint8_t ruleBit(const std::string& name, const Location& location) {
	static const std::map<std::string, Rule> rules = {
		{ "camera", Rule::Hidden },
		{ "shadows", Rule::Shadowless },
		{ "caustics", Rule::Causticless },
	};

	return std::uint8_t(wordIn(rules, name, "a rule is camera, shadows or caustics", location));
}

static Context ruled(const Context& context, const Call& call) {
	if (!call.arguments.positional.empty() || call.arguments.named.empty()) {
		fail(call.expression.location, "rule takes named switches: camera, shadows or caustics");
		return context;
	}
	Context out = context;
	for (const auto& [name, value] : call.arguments.named) {
		const std::uint8_t bit = ruleBit(name, call.expression.location);
		const bool refused     = floatOf(value, call.expression.location) == 0;
		out.rules              = refused ? std::uint8_t(out.rules | bit) : std::uint8_t(out.rules & ~bit);
	}
	return out;
}

static Context grouped(Evaluator& evaluator, const Context& context, const Call& call) {
	expectCount(call, 1);
	if (failed()) {
		return context;
	}
	const Value& name = call.arguments.positional[0];
	if (name.kind != ValueKind::Word) {
		fail(call.expression.location, "group takes a name");
		return context;
	}
	Context out = context;
	out.groups |= groupBit(evaluator.looks, wordOf(name), call.expression.location);
	return out;
}

Context modified(Evaluator& evaluator, const Context& context, const Expression& modifier) {
	if (modifier.modifier == ModifierWord::Coat) {
		return coated(evaluator, context, modifier);
	}
	const Arguments arguments = evaluateArguments(evaluator, modifier);

	const Call call = {
		.arguments  = arguments,
		.expression = modifier,
	};

	if (modifier.modifier == ModifierWord::Turn) {
		return turned(context, call);
	}
	if (modifier.modifier == ModifierWord::Paint) {
		return painted(context, call);
	}
	if (modifier.modifier == ModifierWord::Rule) {
		refusedInTiles(evaluator, modifier.location, "say rules");
		return ruled(context, call);
	}
	if (modifier.modifier == ModifierWord::Group) {
		refusedInTiles(evaluator, modifier.location, "put shapes in a group");
		return grouped(evaluator, context, call);
	}
	expectCount(call, 1);
	if (failed()) {
		return context;
	}
	const std::vector<double> v = vector3(arguments.positional[0], modifier.location);
	if (modifier.modifier == ModifierWord::Scale) {
		return scaled(context, v, modifier.location);
	}
	return composed(context, translation(v));
}

static double determinant(const double m[3][3]) {
	const double a = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]);
	const double b = m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]);
	const double c = m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
	return a - b + c;
}

static double inverseEntry(const double m[3][3], int i, int j) {
	const int firstRow     = (j + 1) % 3;
	const int secondRow    = (j + 2) % 3;
	const int firstColumn  = (i + 1) % 3;
	const int secondColumn = (i + 2) % 3;
	return (m[firstRow][firstColumn] * m[secondRow][secondColumn] - m[firstRow][secondColumn] * m[secondRow][firstColumn]) / determinant(m);
}

Placement placementOf(const Context& context) {
	Placement placement = {
		.linear = {
			{ 0, 0, 0 },
			{ 0, 0, 0 },
			{ 0, 0, 0 },
		},

		.origin  = { 0, 0, 0 },
		.stretch = context.stretch,
	};

	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			placement.linear[i][j] = inverseEntry(context.linear, i, j);
		}
		placement.origin[i] = context.origin[i];
	}
	return placement;
}

}
