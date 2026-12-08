#include "syntax/looks.h"

#include "syntax/builtins.h"
#include "syntax/compile.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/parser.h"
#include "syntax/placement.h"
#include "syntax/settings.h"
#include "syntax/statements.h"
#include "syntax/value.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kodanuki {

std::vector<float> floats(const Value& value, std::size_t count, const Location& location) {
	if (isKnown(value)) {
		return std::vector<float>(count, float(value.number));
	}
	if (value.kind != ValueKind::List || value.items.size() != count) {
		fail(location, "expected " + std::to_string(count) + " numbers");
		return std::vector<float>(count, 0.0f);
	}
	std::vector<float> out;
	for (const Value& item : value.items) {
		expectNumber(item, location);
		out.push_back(float(item.number));
	}
	return out;
}

float floatOf(const Value& value, const Location& location) {
	return float(knownOf(value, location));
}

static std::vector<float> rampStops(const Pattern& pattern) {
	std::vector<float> stops;
	for (const Value& stop : pattern.stops) {
		const std::vector<float> colour = floats(stop, 3, pattern.location);
		stops.insert(stops.end(), colour.begin(), colour.end());
	}
	return stops;
}

static Albedo colourAlbedo(const std::vector<float>& colour) {
	return Albedo {
		.stops     = colour,
		.program   = -1,
		.arguments = 0,
		.world     = false,
	};
}

static Albedo patternAlbedo(Evaluator& evaluator, const Pattern& pattern) {
	Albedo albedo = {
		.stops     = rampStops(pattern),
		.program   = std::int32_t(specialise(evaluator, pattern)),
		.arguments = std::uint32_t(evaluator.scene.arguments.size()),
		.world     = pattern.world,
	};

	pushArguments(evaluator, pattern.arguments);
	return albedo;
}

static Albedo rampAlbedo(Evaluator& evaluator, const Pattern& pattern) {
	if (pattern.stops.empty()) {
		fail(pattern.location, "a pattern paints through ramp(pattern, colours...)");
		return colourAlbedo({ 0, 0, 0 });
	}
	return patternAlbedo(evaluator, pattern);
}

static Albedo makeAlbedo(Evaluator& evaluator, const Value& value, const Location& location) {
	if (value.kind != ValueKind::Pattern) {
		return Albedo {
			.stops     = floats(value, 3, location),
			.program   = -1,
			.arguments = 0,
			.world     = false,
		};
	}
	return rampAlbedo(evaluator, valuePattern(value));
}

struct MaterialField {
	const std::string& name;
	const Value& value;
	const Location& location;
};

static void expectGlass(const Material& material, const MaterialField& field) {
	if (material.kind != MaterialKind::Glass) {
		fail(field.location, "only a glass takes '" + field.name + "'");
	}
}

static void expectFilmed(const Material& material, const MaterialField& field) {
	if (material.kind == MaterialKind::Matte) {
		fail(field.location, "a matte takes no film");
	}
}

static void readMaterialField(Material& material, const MaterialField& field) {
	const std::string& name = field.name;
	if (name == "roughness" || name == "refraction" || name == "strength") {
		float& into = name == "roughness" ? material.roughness : (name == "refraction" ? material.refraction : material.strength);
		into        = floatOf(field.value, field.location);
		return;
	}
	if (name == "film") {
		expectFilmed(material, field);
		const std::vector<float> film = floats(field.value, 2, field.location);
		material.film[0]              = film[0];
		material.film[1]              = film[1];
		return;
	}
	if (name == "dispersion" || name == "scatter" || name == "lean") {
		expectGlass(material, field);
		float& into = name == "dispersion" ? material.dispersion : (name == "scatter" ? material.scatter : material.lean);
		into        = floatOf(field.value, field.location);
		if (material.scatter < 0 || !(std::abs(material.lean) < 1)) {
			fail(field.location, "a scatter is 0 or more and a lean between -1 and 1");
		}
		return;
	}
	if (name == "guided" || name == "relays" || name == "aimed") {
		bool& into = name == "guided" ? material.guided : (name == "relays" ? material.relays : material.aimed);
		into       = floatOf(field.value, field.location) != 0;
		return;
	}
	if (name == "absorb" || name == "glow") {
		Colour& into = name == "absorb" ? material.absorb : material.glow;
		into         = colourFromFloats(floats(field.value, 3, field.location));
		return;
	}
	fail(field.location, "a material has no field '" + name + "'");
}

bool makesMaterial(Builtin builtin) {
	return builtin == Builtin::Matte || builtin == Builtin::Plastic || builtin == Builtin::Metal || builtin == Builtin::Glass;
}

static MaterialKind materialKind(Builtin builtin) {
	switch (builtin) {
		case Builtin::Plastic: return MaterialKind::Plastic;
		case Builtin::Metal: return MaterialKind::Metal;
		case Builtin::Glass: return MaterialKind::Glass;
		default: return MaterialKind::Matte;
	}
}

static Material baseMaterial(MaterialKind kind, const Albedo& albedo) {
	return Material {
		.kind       = kind,
		.albedo     = albedo,
		.roughness  = 0.5f,
		.refraction = 1.5f,
		.dispersion = 0,
		.scatter    = 0,
		.lean       = 0,
		.absorb     = { 0, 0, 0 },
		.glow       = { 0, 0, 0 },
		.strength   = 0,
		.film       = { 0, 1 },
		.guided     = true,
		.relays     = true,
		.aimed      = true,
		.portal     = -1,
	};
}

static Value pushMaterial(Evaluator& evaluator, const Material& material) {
	evaluator.looks.materials.push_back(material);
	Value value    = valueOfKind(ValueKind::Material);
	value.material = std::uint32_t(evaluator.looks.materials.size() - 1);
	return value;
}

Value madeMaterial(Evaluator& evaluator, const Call& call) {
	refusedInTiles(evaluator, call.expression.location, "make a material");
	Material material = baseMaterial(materialKind(call.expression.builtin), colourAlbedo({ 1, 1, 1 }));
	if (material.kind != MaterialKind::Glass) {
		material.albedo = makeAlbedo(evaluator, positional(call, 0), call.expression.location);
	}
	for (const auto& [name, value] : call.arguments.named) {
		const MaterialField field = {
			.name     = name,
			.value    = value,
			.location = call.expression.location,
		};

		readMaterialField(material, field);
	}
	return pushMaterial(evaluator, material);
}

static std::string portalFile(const Call& call) {
	if (call.arguments.positional.empty()) {
		return "";
	}
	const std::string& file = wordOf(call.arguments.positional[0]);
	if (call.arguments.positional.size() > 1 || !file.ends_with(".sdf")) {
		fail(call.expression.location, "a portal takes a file in quotes first, then its fields");
		return "";
	}
	return importedPath(*call.expression.location.file, file);
}

Value madePortal(Evaluator& evaluator, const Call& call) {
	refusedInTiles(evaluator, call.expression.location, "make a material");
	const Affine exit = portalExit(call);
	Portal portal     = {
		.file = portalFile(call),

		.linear = {
			{ 0, 0, 0 },
			{ 0, 0, 0 },
			{ 0, 0, 0 },
		},

		.origin = { 0, 0, 0 },
	};

	std::copy(&exit.linear[0][0], &exit.linear[0][0] + 9, &portal.linear[0][0]);
	std::copy(exit.offset, exit.offset + 3, portal.origin);
	Material material = baseMaterial(MaterialKind::Matte, colourAlbedo({ 1, 1, 1 }));
	material.portal   = std::int32_t(evaluator.looks.portals.size());
	evaluator.looks.portals.push_back(portal);
	return pushMaterial(evaluator, material);
}

static std::optional<Pattern> patternArgument(const Call& call) {
	const Value first = positional(call, 0);
	if (first.kind != ValueKind::Pattern) {
		fail(call.expression.location, call.expression.text + " takes a pattern first");
		return std::nullopt;
	}
	return valuePattern(first);
}

Value worldPattern(const Call& call) {
	expectCount(call, 1);
	const std::optional<Pattern> pattern = patternArgument(call);
	if (!pattern) {
		return numberValue(0);
	}
	Pattern world = *pattern;
	world.world   = true;
	return patternValue(world);
}

Value rampPattern(const Call& call) {
	if (call.arguments.positional.size() < 3) {
		fail(call.expression.location, "ramp takes a pattern and two colours or more");
		return numberValue(0);
	}
	const std::optional<Pattern> pattern = patternArgument(call);
	if (!pattern) {
		return numberValue(0);
	}
	Pattern ramp = *pattern;
	ramp.stops.assign(call.arguments.positional.begin() + 1, call.arguments.positional.end());
	return patternValue(ramp);
}

static Coat blankCoat() {
	return Coat {
		.mask    = CoatMask::Pattern,
		.effect  = CoatEffect::Tint,
		.axis    = { 0, 0, 1 },
		.level   = 0,
		.width   = 0,
		.soft    = 0,
		.pattern = colourAlbedo({}),

		.material = 0,
		.colour   = { 1, 1, 1 },
		.amount   = 0,
		.ragged   = 0,
		.grain    = 1,
		.relief   = Relief::Grain,
		.span     = 1,
		.along    = { 1, 0, 0 },
		.height   = colourAlbedo({}),
	};
}

static float namedFloat(const Call& call, const std::string& name, float otherwise) {
	const auto found = call.arguments.named.find(name);
	return found == call.arguments.named.end() ? otherwise : floatOf(found->second, call.expression.location);
}

static std::vector<float> unitFloats(const Value& value, const Location& location) {
	const std::vector<float> axis = floats(value, 3, location);
	const float size              = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (!(size > 0)) {
		fail(location, "an axis has a length");
		return { 0, 0, 1 };
	}
	return { axis[0] / size, axis[1] / size, axis[2] / size };
}

static std::vector<float> coatAxis(const Call& call, bool positionalAxis) {
	const auto found   = call.arguments.named.find("axis");
	const bool given   = positionalAxis && !call.arguments.positional.empty();
	const Value up     = listValue({ numberValue(0), numberValue(0), numberValue(1) });
	const Value& value = given ? call.arguments.positional[0] : (found == call.arguments.named.end() ? up : found->second);
	return unitFloats(value, call.expression.location);
}

static std::vector<float> namedUnit(const Call& call, const std::string& name, const std::vector<float>& otherwise) {
	const auto found = call.arguments.named.find(name);
	return found == call.arguments.named.end() ? otherwise : unitFloats(found->second, call.expression.location);
}

static void checkNamed(const Call& call, const std::vector<std::string>& known) {
	const std::string unknown = unknownName(call.arguments.named, known);
	if (!unknown.empty()) {
		fail(call.expression.location, call.expression.text + " has no field '" + unknown + "'");
	}
}

static CoatEffect coatEffect(EffectWord effect) {
	switch (effect) {
		case EffectWord::Shade: return CoatEffect::Shade;
		case EffectWord::Rough: return CoatEffect::Rough;
		case EffectWord::Polish: return CoatEffect::Rough;
		case EffectWord::Wet: return CoatEffect::Wet;
		case EffectWord::Glow: return CoatEffect::Glow;
		default: return CoatEffect::Tint;
	}
}

static Coat namedEffect(const Coat& base, const Call& call) {
	const EffectWord effect = call.expression.effect;
	checkNamed(call, { "strength" });
	Coat coat   = base;
	coat.effect = coatEffect(effect);
	if (effect == EffectWord::Tint || effect == EffectWord::Glow) {
		coat.colour = colourFromFloats(floats(positional(call, 0), 3, call.expression.location));
		coat.amount = namedFloat(call, "strength", 1);
		return coat;
	}
	const float amount = floatOf(positional(call, 0), call.expression.location);
	coat.amount        = effect == EffectWord::Polish ? -amount : amount;
	return coat;
}

static Relief reliefOf(const Value& value, const Location& location) {
	static const std::map<std::string, Relief> reliefs = {
		{ "grain", Relief::Grain },
		{ "pits", Relief::Pits },
		{ "streak", Relief::Streak },
	};

	return wordIn(reliefs, wordOf(value), "a bump's relief is grain, pits, streak or a surface", location);
}

static Coat bumpEffect(Evaluator& evaluator, const Coat& base, const Call& call) {
	checkNamed(call, { "span", "along" });
	const Value relief = positional(call, 0);
	const bool pattern = relief.kind == ValueKind::Pattern;
	Coat coat          = base;
	coat.effect        = CoatEffect::Bump;
	coat.relief        = pattern ? Relief::Pattern : reliefOf(relief, call.expression.location);
	coat.height        = pattern ? patternAlbedo(evaluator, valuePattern(relief)) : coat.height;
	coat.amount        = floatOf(positional(call, 1), call.expression.location);
	coat.span          = namedFloat(call, "span", 1);
	coat.along         = math::vectorFromFloats(namedUnit(call, "along", { 1, 0, 0 }));
	if (!pattern && !(coat.span > 0)) {
		fail(call.expression.location, "a bump's span is more than nothing");
	}
	return coat;
}

static Coat withEffect(Evaluator& evaluator, const Coat& base, const Expression& expression) {
	if (expression.effect == EffectWord::Bump) {
		const Arguments arguments = evaluateArguments(evaluator, expression);

		const Call call = {
			.arguments  = arguments,
			.expression = expression,
		};

		return bumpEffect(evaluator, base, call);
	}
	if (expression.effect != EffectWord::None) {
		const Arguments arguments = evaluateArguments(evaluator, expression);

		const Call call = {
			.arguments  = arguments,
			.expression = expression,
		};

		return namedEffect(base, call);
	}
	const Value value = evaluateExpression(evaluator, expression);
	if (value.kind != ValueKind::Material) {
		fail(expression.location, "a coat does tint, shade, rough, polish, wet, glow or a material");
		return base;
	}
	Coat coat     = base;
	coat.effect   = CoatEffect::Paint;
	coat.material = value.material;
	return coat;
}

static Albedo maskPattern(Evaluator& evaluator, const Value& value, const Location& location) {
	if (value.kind != ValueKind::Pattern) {
		fail(location, "a coat's mask reads a surface");
		return colourAlbedo({ 0, 0, 0 });
	}
	return patternAlbedo(evaluator, valuePattern(value));
}

static Coat raggedMask(const Coat& base, const Call& call) {
	Coat coat   = base;
	coat.ragged = namedFloat(call, "ragged", 0);
	coat.grain  = namedFloat(call, "grain", 1);
	return coat;
}

static Coat levelMask(const Coat& base, const Call& call) {
	const bool facing = call.expression.mask == MaskWord::Facing;
	const float sign  = call.expression.mask == MaskWord::Below ? -1.0f : 1.0f;
	checkNamed(call, { "soft", "axis", "level", "ragged", "grain" });
	const std::vector<float> axis = coatAxis(call, facing);
	Coat coat                     = raggedMask(base, call);
	coat.axis                     = math::vectorFromFloats(axis) * double(sign);
	coat.mask                     = facing ? CoatMask::Facing : CoatMask::Above;
	coat.level                    = facing ? namedFloat(call, "level", 0.5f) : sign * floatOf(positional(call, 0), call.expression.location);
	coat.soft                     = namedFloat(call, "soft", facing ? 0.2f : 0.0f);
	return coat;
}

static Coat shapeMask(Evaluator& evaluator, const Coat& base, const Call& call) {
	const bool along = call.expression.mask == MaskWord::Along;
	checkNamed(call, { "soft", "ragged", "grain" });
	Coat coat          = raggedMask(base, call);
	coat.mask          = along ? CoatMask::Along : CoatMask::Inside;
	coat.pattern       = maskPattern(evaluator, positional(call, 0), call.expression.location);
	coat.pattern.world = true;
	coat.width         = along ? floatOf(positional(call, 1), call.expression.location) : 0.0f;
	coat.soft          = namedFloat(call, "soft", 0);
	return coat;
}

static Coat withMask(Evaluator& evaluator, const Coat& base, const Expression& expression) {
	if (expression.mask != MaskWord::None) {
		const Arguments arguments = evaluateArguments(evaluator, expression);

		const Call call = {
			.arguments  = arguments,
			.expression = expression,
		};

		const bool shaped = expression.mask == MaskWord::Inside || expression.mask == MaskWord::Along;
		return shaped ? shapeMask(evaluator, base, call) : levelMask(base, call);
	}
	Coat coat    = base;
	coat.mask    = CoatMask::Pattern;
	coat.pattern = maskPattern(evaluator, evaluateExpression(evaluator, expression), expression.location);
	return coat;
}

constexpr const char* coatForms = "coat takes an effect and a mask, a bump alone, or a coat";

static Coat everywhere(const Coat& base) {
	Coat coat = base;
	coat.mask = CoatMask::Everywhere;
	return coat;
}

static bool bareBump(const Expression& call) {
	return call.items.size() == 1 && call.items[0].effect == EffectWord::Bump;
}

bool makesCoat(const Expression& call) {
	return call.items.size() != 1 || bareBump(call);
}

static Coat madeCoat(Evaluator& evaluator, const Expression& call) {
	const Coat effect = withEffect(evaluator, blankCoat(), call.items[0]);
	return bareBump(call) ? everywhere(effect) : withMask(evaluator, effect, call.items[1]);
}

static Value pushCoat(Evaluator& evaluator, const Coat& coat) {
	evaluator.looks.coats.push_back(coat);
	Value value = valueOfKind(ValueKind::Coat);
	value.coat  = std::uint32_t(evaluator.looks.coats.size() - 1);
	return value;
}

static Value newCoat(Evaluator& evaluator, const Expression& call) {
	if (evaluator.tiled) {
		fail(call.location, "tiles may only use coats made before them");
		return numberValue(0);
	}
	if ((call.items.size() != 2 && !bareBump(call)) || !unnamedItems(call)) {
		fail(call.location, coatForms);
		return numberValue(0);
	}
	return pushCoat(evaluator, madeCoat(evaluator, call));
}

Value coatValue(Evaluator& evaluator, const Expression& call) {
	if (makesCoat(call)) {
		return newCoat(evaluator, call);
	}
	const Value value = evaluateExpression(evaluator, call.items[0]);
	if (value.kind != ValueKind::Coat || !unnamedItems(call)) {
		fail(call.location, coatForms);
	}
	return value;
}

Context coated(Evaluator& evaluator, const Context& context, const Expression& modifier) {
	const Value coat = coatValue(evaluator, modifier);
	if (failed()) {
		return context;
	}
	Context out = context;
	out.coats.insert(out.coats.begin(), coat.coat);
	return out;
}

std::uint32_t defaultMaterial(Evaluator& evaluator) {
	if (evaluator.defaultMaterial < 0) {
		const Material grey = baseMaterial(MaterialKind::Matte, colourAlbedo({ 0.8f, 0.8f, 0.8f }));
		const Value pushed  = pushMaterial(evaluator, grey);

		evaluator.defaultMaterial = std::int32_t(pushed.material);
	}
	return std::uint32_t(evaluator.defaultMaterial);
}

}
