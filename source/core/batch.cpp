#include "core/batch.h"

#include <cstddef>
#include <type_traits>

namespace kodanuki {

static_assert(std::is_trivially_copyable_v<Ray>, "a slot's ray is plain data");
static_assert(std::is_trivially_copyable_v<Hit>, "a slot's hit is plain data");
static_assert(sizeof(Ray) == 36, "a ray is nine floats and a word");
static_assert(sizeof(Hit) == 56, "a hit is nine floats and five words");
static_assert(std::is_trivially_copyable_v<PixelSample>, "a slot's sample is plain data");

Pool emptyPool(int capacity) {
	const std::size_t slots = std::size_t(capacity);
	return Pool {
		.capacity = capacity,
		.phases   = std::vector<WalkPhase>(slots, WalkPhase::Free),
		.answered = std::vector<std::uint8_t>(slots, 0),
		.kinds    = std::vector<RayKind>(slots, RayKind::Camera),
		.rays     = std::vector<Ray>(slots),
		.worlds   = std::vector<std::uint32_t>(slots, 0),
		.hits     = std::vector<Hit>(slots),
		.samples  = std::vector<PixelSample>(slots),
	};
}

std::string rayKindName(RayKind kind) {
	switch (kind) {
		case RayKind::Camera: return "camera";
		case RayKind::Scatter: return "scatter";
		case RayKind::Inside: return "inside";
		case RayKind::Shadow: return "shadow";
	}

	return "camera";
}

bool waitsOnRay(WalkPhase phase) {
	return phase == WalkPhase::Leading || phase == WalkPhase::Flying || phase == WalkPhase::Lighting;
}

} // namespace kodanuki
