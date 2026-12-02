#include "viewer/places.h"

#include <algorithm>
#include <cmath>

namespace kodanuki::viewer {

constexpr int gridLevels = 30;

EyePlace eyePlaceOf(const Region& region, const math::Vector& eye) {
	const double top  = double(1 << gridLevels);
	const double unit = region.size[0] / top;
	EyePlace found    = {
		.place    = {},
		.fraction = {},
		.unit     = float(unit),
	};
	for (int axis = 0; axis < 3; ++axis) {
		const double places  = (math::component(eye, axis) - region.lower[axis]) / unit;
		const double held    = std::clamp(std::floor(places), 1 - top, 2 * top - 1);
		found.place[axis]    = std::int32_t(held);
		found.fraction[axis] = float(places - held);
	}
	return found;
}

}
