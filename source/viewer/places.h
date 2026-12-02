#pragma once

#include "core/geometry.h"
#include "math/vector.h"

#include <array>
#include <cstdint>

namespace kodanuki::viewer {

/**
 * The eye on the shader's grid of 2^30 places a side over the region.
 */
struct EyePlace {
	/**
	 * The eye's integer place, clamped to [1 - 2^30, 2^31 - 1] so that the
	 * shader's place sums stay in an int.
	 */
	std::array<std::int32_t, 3> place;
	/**
	 * The eye from its integer place, in places: within it, or beyond it
	 * for an eye clamped far out.
	 */
	std::array<float, 3> fraction;
	/**
	 * One place's length.
	 */
	float unit;
};

/**
 * Return the eye's place on the grid over a region.
 *
 * @param region The region.
 * @param eye The eye.
 */
EyePlace eyePlaceOf(const Region& region, const math::Vector& eye);

}
