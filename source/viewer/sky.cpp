#include "viewer/sky.h"
#include "plugins/transport/paths/feature.h"
#include "plugins/transport/paths/light/light.h"
#include "shader/frame_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kodanuki::viewer {

static_assert(skyMapStart == skyShapeCount + 1, "the sun's share lies between the coefficients and the map");

using Shapes = std::array<double, skyShapeCount>;

constexpr int sunDraws = 16;

constexpr std::array<double, 3> bandWeights = { 1.0, 2.0 / 3.0, 1.0 / 4.0 };

static double skyRowPlace(double row) {
	return 2.0 * row / skyHeight - 1.0;
}

static double skyRowHeight(double row) {
	const double s = skyRowPlace(row);
	return s * std::abs(s);
}

static math::Vector skyTexelDirection(std::uint32_t column, std::uint32_t row) {
	const double z       = skyRowHeight(row + 0.5);
	const double bearing = 2.0 * math::pi * (column + 0.5) / skyWidth - math::pi;
	const double across  = std::sqrt(std::max(1.0 - z * z, 0.0));
	return { across * std::cos(bearing), across * std::sin(bearing), z };
}

static double skyTexelAngle(std::uint32_t row) {
	return 2.0 * math::pi / skyWidth * (skyRowHeight(row + 1.0) - skyRowHeight(row));
}

static Shapes shapesAt(const math::Vector& n) {
	return { 0.282095, 0.488603 * n.y, 0.488603 * n.z, 0.488603 * n.x, 1.092548 * n.x * n.y, 1.092548 * n.y * n.z, 0.315392 * (3.0 * n.z * n.z - 1.0), 1.092548 * n.x * n.z, 0.546274 * (n.x * n.x - n.y * n.y) };
}

static double bandWeight(std::uint32_t k) {
	return k == 0 ? bandWeights[0] : (k < 4 ? bandWeights[1] : bandWeights[2]);
}

static std::vector<Colour> skyMapOf(const Features& features, const GradientSky& sky) {
	std::vector<Colour> map;
	for (std::uint32_t row = 0; row < skyHeight; ++row) {
		for (std::uint32_t column = 0; column < skyWidth; ++column) {
			map.push_back(skyColourAt(features, sky, skyTexelDirection(column, row)));
		}
	}
	return map;
}

static std::array<Colour, skyShapeCount> skyShapesOf(const std::vector<Colour>& map) {
	std::array<Colour, skyShapeCount> sums = {};
	for (std::uint32_t row = 0; row < skyHeight; ++row) {
		for (std::uint32_t column = 0; column < skyWidth; ++column) {
			const Shapes shapes = shapesAt(skyTexelDirection(column, row));
			for (std::uint32_t k = 0; k < skyShapeCount; ++k) {
				sums[k] = sums[k] + map[row * skyWidth + column] * (shapes[k] * skyTexelAngle(row) * bandWeight(k));
			}
		}
	}
	return sums;
}

static std::array<float, 4> skyTexelOf(const Colour& colour) {
	return { float(colour.red), float(colour.green), float(colour.blue), 0 };
}

static std::uint32_t viewedSun(const Lighting& lighting) {
	for (std::uint32_t light = 0; light < lighting.lights.size(); ++light) {
		if (lighting.lights[light].kind == LightKind::Sun || lighting.lights[light].kind == LightKind::Directional) {
			return light;
		}
	}
	return std::uint32_t(lighting.lights.size());
}

static double shareOf(double arrived, double sent) {
	return sent > 0 ? arrived / sent : 1;
}

static Colour sunShareOf(const Features& features, const SceneFile& file) {
	const std::uint32_t light = viewedSun(file.lighting);
	if (light == file.lighting.lights.size()) {
		return { 1, 1, 1 };
	}
	Colour sent    = { 0, 0, 0 };
	Colour arrived = { 0, 0, 0 };
	for (int draw = 0; draw < sunDraws; ++draw) {
		const Wavelengths wavelengths = spreadWavelengths((double(draw) + 0.5) / sunDraws);
		const LampQuery query         = {
			.light       = light,
			.point       = file.shot.camera.eye,
			.toward      = math::normalized(file.lighting.lights[light].direction),
			.radiance    = spectrumOf(file.lighting.lights[light].power, wavelengths),
			.wavelengths = wavelengths,
		};
		sent    = sent + colourOf(wavelengths, query.radiance);
		arrived = arrived + colourOf(wavelengths, lampAt(features, query));
	}
	return { shareOf(arrived.red, sent.red), shareOf(arrived.green, sent.green), shareOf(arrived.blue, sent.blue) };
}

std::vector<std::array<float, 4>> bakedSky(const SceneFile& file, int threads) {
	const Features features                        = featuresOf(featureQueryOf(file, threads));
	const std::vector<Colour> map                  = skyMapOf(features, lightsOf(file.lighting).sky);
	const std::array<Colour, skyShapeCount> shapes = skyShapesOf(map);
	std::vector<std::array<float, 4>> baked;
	for (const Colour& shape : shapes) {
		baked.push_back(skyTexelOf(shape));
	}
	baked.push_back(skyTexelOf(sunShareOf(features, file)));
	for (const Colour& texel : map) {
		baked.push_back(skyTexelOf(texel));
	}
	return baked;
}

}
