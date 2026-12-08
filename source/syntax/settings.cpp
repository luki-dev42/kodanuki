#include "syntax/settings.h"

#include "syntax/builtins.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/looks.h"
#include "syntax/parser.h"
#include "syntax/placement.h"
#include "syntax/value.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kodanuki {

template <typename T>
T wordIn(const std::map<std::string, T>& words, const std::string& word, const std::string& message, const Location& location) {
	const auto found = words.find(word);
	if (found == words.end()) {
		fail(location, message);
		return T();
	}
	return found->second;
}

struct Fields {
	std::map<std::string, Value> values;
	const Statement& setting;
};

static bool hasField(const Fields& fields, const std::string& name) {
	return fields.values.contains(name);
}

static void readColour(const Fields& fields, const std::string& name, Colour& into) {
	if (hasField(fields, name)) {
		into = colourFromFloats(floats(fields.values.at(name), 3, fields.setting.location));
	}
}

static void readVector(const Fields& fields, const std::string& name, math::Vector& into) {
	if (hasField(fields, name)) {
		into = math::vectorFromFloats(floats(fields.values.at(name), 3, fields.setting.location));
	}
}

static void readFloat(const Fields& fields, const std::string& name, float& into) {
	if (hasField(fields, name)) {
		into = floatOf(fields.values.at(name), fields.setting.location);
	}
}

static void readInt(const Fields& fields, const std::string& name, int& into) {
	if (hasField(fields, name)) {
		into = int(floatOf(fields.values.at(name), fields.setting.location));
	}
}

static void checkFields(const Fields& fields, const std::vector<std::string>& known) {
	const std::string unknown = unknownName(fields.values, known);
	if (!unknown.empty()) {
		fail(fields.setting.location, fields.setting.text + " has no field '" + unknown + "'");
	}
}

static bool splitNamed(int split) {
	return split == 0 || split == 1 || split == 2 || split == 4 || split == 8;
}

static void readRender(Shot& shot, const Fields& fields) {
	checkFields(fields, { "width", "height", "tolerance", "margin", "seed", "far", "coarseness", "samples", "batch", "split", "surfaces", "collisions" });
	readInt(fields, "width", shot.render.width);
	readInt(fields, "height", shot.render.height);
	readFloat(fields, "tolerance", shot.render.tolerance);
	readFloat(fields, "margin", shot.render.margin);
	readInt(fields, "seed", shot.render.seed);
	readFloat(fields, "far", shot.render.far);
	readFloat(fields, "coarseness", shot.render.coarseness);
	readInt(fields, "samples", shot.render.samples);
	readInt(fields, "batch", shot.render.batch);
	readInt(fields, "split", shot.render.split);
	readInt(fields, "surfaces", shot.render.surfaces);
	readInt(fields, "collisions", shot.render.collisions);
	if (!(shot.render.margin > 0)) {
		fail(fields.setting.location, "a render's margin must be above zero");
	}
	if (!(shot.render.coarseness > 0)) {
		fail(fields.setting.location, "a render's coarseness must be above zero");
	}
	if (shot.render.surfaces < 1) {
		fail(fields.setting.location, "a render's surfaces must be at least one");
	}
	if (shot.render.collisions < 1) {
		fail(fields.setting.location, "a render's collisions must be at least one");
	}
	if (!splitNamed(shot.render.split)) {
		fail(fields.setting.location, "a render's split must be 0, 1, 2, 4 or 8");
	}
}

static void readCamera(Shot& shot, const Fields& fields) {
	checkFields(fields, { "eye", "target", "up", "fov", "aperture", "focus" });
	readVector(fields, "eye", shot.camera.eye);
	readVector(fields, "target", shot.camera.target);
	readVector(fields, "up", shot.camera.up);
	readFloat(fields, "fov", shot.camera.fov);
	readFloat(fields, "aperture", shot.camera.aperture);
	readFloat(fields, "focus", shot.camera.focus);
}

static std::vector<double> clipCuts(const Fields& fields, double duration) {
	const Value& cuts = fields.values.at("cuts");
	if (cuts.kind != ValueKind::List) {
		fail(fields.setting.location, "cuts is a list of times");
		return {};
	}
	std::vector<double> times;
	for (const Value& cut : cuts.items) {
		times.push_back(knownOf(cut, fields.setting.location));
		const bool rising = times.size() < 2 || times.back() > times[times.size() - 2];
		if (!rising || !(times.back() > 0 && times.back() < duration)) {
			fail(fields.setting.location, "a clip's cuts rise and lie inside it");
			return {};
		}
	}
	return times;
}

static void readClip(Shot& shot, const Fields& fields) {
	checkFields(fields, { "duration", "rate", "cuts" });
	if (!hasField(fields, "duration")) {
		fail(fields.setting.location, "a clip has a duration");
		return;
	}
	shot.clip.duration = knownOf(fields.values.at("duration"), fields.setting.location);
	shot.clip.rate     = hasField(fields, "rate") ? knownOf(fields.values.at("rate"), fields.setting.location) : shot.clip.rate;
	if (!(shot.clip.duration > 0) || !(shot.clip.rate > 0)) {
		fail(fields.setting.location, "a clip's duration and rate are above 0");
		return;
	}
	shot.clip.cuts = hasField(fields, "cuts") ? clipCuts(fields, shot.clip.duration) : std::vector<double> {};
}

static Curve curveOf(const Fields& fields) {
	static const std::map<std::string, Curve> curves = {
		{ "filmic", Curve::Filmic },
		{ "clamped", Curve::Clamped },
	};

	return wordIn(curves, wordOf(fields.values.at("curve")), "a curve is filmic or clamped", fields.setting.location);
}

static void readGrade(Shot& shot, const Fields& fields) {
	checkFields(fields, { "exposure", "curve" });
	readFloat(fields, "exposure", shot.grade.exposure);
	if (hasField(fields, "curve")) {
		shot.grade.curve = curveOf(fields);
	}
}

static SkyKind skyKind(const Fields& fields) {
	static const std::map<std::string, SkyKind> kinds = {
		{ "gradient", SkyKind::Gradient },
		{ "physical", SkyKind::Physical },
		{ "painted", SkyKind::Painted },
	};

	return wordIn(kinds, fields.setting.word, "a sky is gradient, physical or painted", fields.setting.location);
}

static SkyStop skyStopOf(const Value& value, const Location& location) {
	const std::vector<float> numbers = floats(value, 4, location);
	if (numbers[0] < -1 || numbers[0] > 1) {
		fail(location, "a stop's height is from -1 to 1");
	}
	return SkyStop {
		.height = numbers[0],
		.colour = { numbers[1], numbers[2], numbers[3] },
	};
}

static void readStops(const Fields& fields, const std::string& name, std::vector<SkyStop>& into) {
	if (!hasField(fields, name)) {
		return;
	}
	const Value& run = fields.values.at(name);
	if (run.kind != ValueKind::List || run.items.size() < 2) {
		fail(fields.setting.location, "a run of a painted sky is two stops or more");
		return;
	}
	into.clear();
	for (const Value& item : run.items) {
		into.push_back(skyStopOf(item, fields.setting.location));
		if (into.size() > 1 && !(into.back().height > into[into.size() - 2].height)) {
			fail(fields.setting.location, "a painted sky's stops rise from one to the next");
			return;
		}
	}
}

static void readPainted(Lighting& lighting, const Fields& fields) {
	checkFields(fields, { "day", "dusk", "night", "glow", "strength", "spread" });
	readStops(fields, "day", lighting.sky.painted.day);
	readStops(fields, "dusk", lighting.sky.painted.dusk);
	readStops(fields, "night", lighting.sky.painted.night);
}

static void readSkyGlow(Lighting& lighting, const Fields& fields) {
	readColour(fields, "glow", lighting.sky.glow);
	readFloat(fields, "strength", lighting.sky.strength);
	readFloat(fields, "spread", lighting.sky.spread);
}

static void readSky(Lighting& lighting, const Fields& fields) {
	lighting.sky.kind = skyKind(fields);
	readSkyGlow(lighting, fields);
	if (lighting.sky.kind == SkyKind::Painted) {
		readPainted(lighting, fields);
		return;
	}
	checkFields(fields, { "zenith", "horizon", "ground", "haze", "glow", "strength", "spread" });
	readColour(fields, "zenith", lighting.sky.zenith);
	readColour(fields, "horizon", lighting.sky.horizon);
	readColour(fields, "ground", lighting.sky.ground);
	readFloat(fields, "haze", lighting.sky.haze);
}

static void readClouds(Lighting& lighting, const Fields& fields) {
	checkFields(fields, { "height", "thickness", "cover", "density", "span" });
	lighting.clouds.present = true;
	readFloat(fields, "height", lighting.clouds.height);
	readFloat(fields, "thickness", lighting.clouds.thickness);
	readFloat(fields, "cover", lighting.clouds.cover);
	readFloat(fields, "density", lighting.clouds.density);
	readFloat(fields, "span", lighting.clouds.span);
}

static void readStars(Lighting& lighting, const Fields& fields) {
	checkFields(fields, { "count", "strength", "angle", "axis" });
	lighting.stars.present = true;
	readFloat(fields, "count", lighting.stars.count);
	readFloat(fields, "strength", lighting.stars.strength);
	readFloat(fields, "angle", lighting.stars.angle);
	readVector(fields, "axis", lighting.stars.axis);
	if (!(lighting.stars.count >= 1)) {
		fail(fields.setting.location, "stars number one or more");
	}
}

static std::uint64_t reachedGroups(Looks& looks, const Fields& fields) {
	const Value& names = fields.values.at("reaches");
	if (names.kind != ValueKind::List) {
		fail(fields.setting.location, "reaches is a list of group names");
		return 0;
	}
	std::uint64_t reached = 0;
	for (const Value& name : names.items) {
		if (name.kind != ValueKind::Word) {
			fail(fields.setting.location, "reaches is a list of group names");
			return 0;
		}
		reached |= groupBit(looks, wordOf(name), fields.setting.location);
	}
	return reached;
}

static LightKind lightKind(const Fields& fields) {
	static const std::map<std::string, LightKind> kinds = {
		{ "point", LightKind::Point },
		{ "directional", LightKind::Directional },
		{ "sphere", LightKind::Sphere },
		{ "quad", LightKind::Quad },
		{ "sun", LightKind::Sun },
		{ "moon", LightKind::Moon },
	};

	return wordIn(kinds, fields.setting.word, "a light is point, directional, sphere, quad, sun or moon", fields.setting.location);
}

static void readLight(Lighting& lighting, Looks& looks, const Fields& fields) {
	checkFields(fields, { "at", "direction", "along", "across", "radius", "angle", "power", "reaches", "caustics" });

	Light light = {
		.kind      = lightKind(fields),
		.at        = { 0, 0, 0 },
		.direction = { 0, 0, 1 },
		.along     = { 1, 0, 0 },
		.across    = { 0, 1, 0 },
		.radius    = 0,
		.angle     = 0.0093f,
		.power     = { 1, 1, 1 },
		.reaches   = 0,
		.caustics  = true,
	};

	readVector(fields, "at", light.at);
	readVector(fields, "direction", light.direction);
	readVector(fields, "along", light.along);
	readVector(fields, "across", light.across);
	readFloat(fields, "radius", light.radius);
	readFloat(fields, "angle", light.angle);
	readColour(fields, "power", light.power);
	light.reaches  = hasField(fields, "reaches") ? reachedGroups(looks, fields) : 0;
	light.caustics = !hasField(fields, "caustics") || floatOf(fields.values.at("caustics"), fields.setting.location) != 0;
	lighting.lights.push_back(light);
}

static Fields evaluateFields(Evaluator& evaluator, const Statement& setting) {
	Fields fields = {
		.values  = {},
		.setting = setting,
	};

	for (std::size_t i = 0; i < setting.names.size(); ++i) {
		fields.values[setting.names[i]] = evaluateExpression(evaluator, setting.expressions[i]);
	}
	return fields;
}

static void runCamera(Evaluator& evaluator, const Fields& fields) {
	readCamera(evaluator.shot, fields);
	evaluator.eye = evaluator.shot.camera.eye;
}

void runSetting(Evaluator& evaluator, const Statement& setting) {
	const Fields fields = evaluateFields(evaluator, setting);
	switch (setting.setting) {
		case SettingWord::Render: return readRender(evaluator.shot, fields);
		case SettingWord::Camera: return runCamera(evaluator, fields);
		case SettingWord::Grade: return readGrade(evaluator.shot, fields);
		case SettingWord::Clip: return readClip(evaluator.shot, fields);
		case SettingWord::Clouds: return readClouds(evaluator.lighting, fields);
		case SettingWord::Stars: return readStars(evaluator.lighting, fields);
		case SettingWord::Sky: return readSky(evaluator.lighting, fields);
		case SettingWord::Light: return readLight(evaluator.lighting, evaluator.looks, fields);
		case SettingWord::None: return;
	}
}

static Render defaultRender() {
	return Render {
		.width      = 960,
		.height     = 600,
		.tolerance  = 2,
		.margin     = 1,
		.seed       = 1,
		.far        = 1000,
		.coarseness = 1,
		.samples    = 0,
		.batch      = 0,
		.split      = 0,
		.surfaces   = 10,
		.collisions = 256,
	};
}

static Camera defaultCamera() {
	return Camera {
		.eye      = { 0, -5, 1 },
		.target   = { 0, 0, 0 },
		.up       = { 0, 0, 1 },
		.fov      = 0.8f,
		.aperture = 0,
		.focus    = 0,
	};
}

static Grade defaultGrade() {
	return Grade {
		.exposure = 1,
		.curve    = Curve::Filmic,
	};
}

static std::vector<SkyStop> stopsOf(const std::vector<std::array<float, 4>>& rows) {
	std::vector<SkyStop> stops;
	for (const std::array<float, 4>& row : rows) {
		const SkyStop stop = {
			.height = row[0],
			.colour = { row[1], row[2], row[3] },
		};

		stops.push_back(stop);
	}
	return stops;
}

static PaintedSky defaultPainted() {
	const std::vector<std::array<float, 4>> day = {
		{ -1, 0.05f, 0.045f, 0.04f },
		{ -0.02f, 0.10f, 0.09f, 0.08f },
		{ 0, 0.22f, 0.32f, 0.50f },
		{ 0.12f, 0.06f, 0.16f, 0.45f },
		{ 1, 0.01f, 0.05f, 0.30f },
	};

	const std::vector<std::array<float, 4>> dusk = {
		{ -1, 0.015f, 0.01f, 0.01f },
		{ -0.02f, 0.05f, 0.025f, 0.015f },
		{ 0, 0.60f, 0.22f, 0.05f },
		{ 0.08f, 0.40f, 0.12f, 0.07f },
		{ 0.30f, 0.08f, 0.05f, 0.14f },
		{ 1, 0.012f, 0.02f, 0.08f },
	};

	const std::vector<std::array<float, 4>> night = {
		{ -1, 0.002f, 0.002f, 0.003f },
		{ 0, 0.010f, 0.014f, 0.030f },
		{ 1, 0.002f, 0.004f, 0.012f },
	};

	return PaintedSky {
		.day   = stopsOf(day),
		.dusk  = stopsOf(dusk),
		.night = stopsOf(night),
	};
}

static Sky defaultSky() {
	return Sky {
		.kind     = SkyKind::Gradient,
		.zenith   = { 0.05f, 0.13f, 0.34f },
		.horizon  = { 0.26f, 0.40f, 0.62f },
		.ground   = { 0.10f, 0.09f, 0.08f },
		.haze     = 3,
		.glow     = { 0, 0, 0 },
		.strength = 1,
		.spread   = 0.12f,
		.painted  = defaultPainted(),
	};
}

static Stars defaultStars() {
	return Stars {
		.present  = false,
		.count    = 3000,
		.strength = 2,
		.angle    = 0.003f,
		.axis     = { 0, 0.4f, 0.9f },
	};
}

static Clouds defaultClouds() {
	return Clouds {
		.present   = false,
		.height    = 1500,
		.thickness = 1200,
		.cover     = 0.45f,
		.density   = 0.03f,
		.span      = 3000,
	};
}

SceneFile emptySceneFile() {
	const Scene scene = {
		.programs       = {},
		.arguments      = {},
		.leaves         = {},
		.nodes          = {},
		.objects        = {},
		.objectPrograms = {},
		.tiles          = {},
		.tileLeaves     = nullptr,
	};

	const Looks looks = {
		.materials = {},
		.coats     = {},
		.groups    = {},
		.portals   = {},
	};

	const Lighting lighting = {
		.lights = {},
		.sky    = defaultSky(),
		.clouds = defaultClouds(),
		.stars  = defaultStars(),
	};

	const Clip still = {
		.duration = 0,
		.rate     = 24,
		.cuts     = {},
	};

	const Shot shot = {
		.camera = defaultCamera(),
		.render = defaultRender(),
		.grade  = defaultGrade(),
		.clip   = still,
	};

	return SceneFile {
		.scene    = scene,
		.looks    = looks,
		.lighting = lighting,
		.shot     = shot,
		.timed    = false,
	};
}

template Relief wordIn(const std::map<std::string, Relief>&, const std::string&, const std::string&, const Location&);
template Rule wordIn(const std::map<std::string, Rule>&, const std::string&, const std::string&, const Location&);

}
