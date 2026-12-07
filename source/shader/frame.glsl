/**
 * What every pass of a scene frame reads of the frame: the camera as
 * push constants (`camera`), the frame block (`treeFrame`), the leaves'
 * placements (`placements`), a pixel's camera ray and footprint, the
 * samples the shadow rays spread by and a lamp's point they aim at, and
 * the normal's octahedral folding the hits use.
 */
#ifndef FRAME_GLSL
#define FRAME_GLSL

#include "frame_layout.h"

layout(push_constant) uniform CameraConstants {
	CameraBlock camera;
};

layout(std430, binding = frameBinding) readonly buffer FrameBuffer {
	FrameBlock treeFrame;
};

layout(std430, binding = placementsBinding) readonly buffer Placements {
	PlacementRecord placements[];
};

/**
 * The ratio of a circle's circumference to its diameter.
 */
const float pi = 3.14159265;

/**
 * Where a ray ends that has no end: past everything.
 */
const float noEnd = 3.0e38;

/**
 * The kind of a pixel's ray toward the sun, which sets its samples'
 * offset (`sampleSpot()`).
 */
const uint sunRay = 0u;

/**
 * The kind of a pixel's occlusion ray, about the normal.
 */
const uint occlusionRay = 1u;

/**
 * The kind of a pixel's ray toward a lamp.
 */
const uint lampRay = 2u;

/**
 * Return a pixel's camera ray, through the pixel's centre, unit.
 *
 * @param pixel The pixel.
 */
vec3 pixelRay(uvec2 pixel) {
	const vec2 film = (vec2(pixel) + 0.5) / vec2(camera.width, camera.height) * 2.0 - 1.0;
	return normalize(camera.forward.xyz + film.x * camera.right.xyz - film.y * camera.up.xyz);
}

/**
 * Return the footprint of a drawn pixel at a distance from the eye: the
 * height it covers there.
 *
 * @param distance The distance.
 */
float footprintAt(float distance) {
	return distance * 2.0 * length(camera.up.xyz) / float(camera.height);
}

/**
 * Return how far off a surface a ray that leaves it starts: two
 * footprints or twice how far the leaf's surface may stray, at least a
 * millimetre.
 *
 * @param distance The surface's distance from the eye.
 * @param loosened How far the leaf's surface may stray.
 */
float surfaceLift(float distance, float loosened) {
	return max(max(2.0 * footprintAt(distance), 2.0 * loosened), 1e-3);
}

/**
 * Return whether the scene has a sun of power.
 */
bool hasSun() {
	return max(treeFrame.sunPower.x, max(treeFrame.sunPower.y, treeFrame.sunPower.z)) > 0.0;
}

/**
 * Return a hash of a word, its bits well mixed.
 *
 * @param x The word.
 */
uint hashed(uint x) {
	x ^= x >> 16;
	x *= 0x7FEB352Du;
	x ^= x >> 15;
	x *= 0x846CA68Bu;
	x ^= x >> 16;
	return x;
}

/**
 * Which of a pixel's spread samples a ray of a kind takes.
 */
struct SampleSlot {
	/**
	 * The pixel.
	 */
	uvec2 pixel;
	/**
	 * Which of the pixel's rays of its kind.
	 */
	uint ray;
	/**
	 * How many rays of each kind the pixel traces.
	 */
	uint rays;
};

/**
 * Return a sample of a sequence whose points spread evenly however
 * many are taken (Roberts' R2), from a start.
 *
 * @param index Which point.
 * @param start Where the sequence starts, as integer fractions.
 */
vec2 spreadPoint(uint index, uvec2 start) {
	return vec2((uvec2(3242174889u, 2447445413u) * index + start) >> 8u) / 16777216.0;
}

/**
 * Return a path end's lamp sample: each shown pixel the drawn pixel's
 * samples land on (one each `jitterPhases` frames) takes the next point
 * of its own spread sequence (`spreadPoint()`), so the samples the
 * upscaler gathers there spread evenly over the lamps.
 *
 * @param pixel The drawn pixel.
 */
vec2 pathSpot(uvec2 pixel) {
	const uint frame = treeFrame.lighting.y;
	const uint seed  = hashed((pixel.x % 3u + 3u * (pixel.y % 3u)) * jitterPhases + frame % jitterPhases);
	return spreadPoint(frame / jitterPhases, uvec2(seed, hashed(seed)));
}

/**
 * Return a ray's sample: one of the 9 times `rays` spread over the
 * pixel's 3 by 3 block, moved by the frame's offset of its kind.
 *
 * @param slot Which of the pixel's samples.
 * @param kind The kind of ray (`sunRay`, ...), which sets the frame's
 * offset.
 */
vec2 sampleSpot(SampleSlot slot, uint kind) {
	const uint place = (slot.pixel.x % 3u + 3u * (slot.pixel.y % 3u)) * slot.rays + slot.ray;
	const uint seed  = hashed(treeFrame.lighting.y * 8u + kind);
	return fract(vec2(0.7548777, 0.5698403) * float(place) + vec2(seed & 0xFFFFu, seed >> 16) / 65536.0);
}

/**
 * Return how much of each lamp a point sees where no ray looked: all.
 */
float[maxLamps] allSeen() {
	float seen[maxLamps];
	for (uint k = 0u; k < maxLamps; ++k) {
		seen[k] = 1.0;
	}
	return seen;
}

/**
 * Return a unit vector across a unit vector.
 *
 * @param n The vector.
 */
vec3 sideOf(vec3 n) {
	return normalize(cross(n, abs(n.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
}

/**
 * Return a lamp's point a shadow ray aims at: on a quad as a sample
 * spreads it, on a sphere's disc facing the start, else the lamp's
 * place.
 *
 * @param lamp The lamp.
 * @param start Where the ray starts, in the world.
 * @param u The sample, [0, 1) each way.
 */
vec3 lampPoint(LampRecord lamp, vec3 start, vec2 u) {
	const uint kind = uint(lamp.power.w);
	if (kind == quadLamp) {
		return lamp.at.xyz + u.x * lamp.along.xyz + u.y * lamp.across.xyz;
	}
	if (kind != sphereLamp) {
		return lamp.at.xyz;
	}
	const vec3 toward = normalize(lamp.at.xyz - start);
	const vec3 side   = sideOf(toward);
	const float r     = sqrt(u.x) * lamp.at.w;
	const float angle = 2.0 * pi * u.y;
	return lamp.at.xyz + r * cos(angle) * side + r * sin(angle) * cross(toward, side);
}

/**
 * Return the way from a start toward a lamp's point a shadow ray aims at
 * (`lampPoint()`): the unit direction, and in w how far the point is
 * (`noEnd` for a directional lamp).
 *
 * @param lamp The lamp.
 * @param start Where the ray starts, from the eye.
 * @param u The sample, [0, 1) each way.
 */
vec4 towardLamp(LampRecord lamp, vec3 start, vec2 u) {
	const bool directional = uint(lamp.power.w) == directionalLamp;
	const vec3 offset      = directional ? lamp.along.xyz : lampPoint(lamp, camera.eye.xyz + start, u) - camera.eye.xyz - start;
	return vec4(offset / max(length(offset), 1e-6), directional ? noEnd : length(offset));
}

/**
 * Return a unit vector folded onto the octahedron's square, [-1, 1]
 * each way.
 *
 * @param n The vector.
 */
vec2 octahedral(vec3 n) {
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	return n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
}

/**
 * Return the unit vector a point of the octahedron's square stands
 * for.
 *
 * @param o The point.
 */
vec3 fromOctahedral(vec2 o) {
	vec3 n = vec3(o, 1.0 - abs(o.x) - abs(o.y));
	if (n.z < 0.0) {
		n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
	}
	return normalize(n);
}

/**
 * Return the normal a hit record holds.
 *
 * @param record The hit record.
 */
vec3 recordNormal(vec4 record) {
	return fromOctahedral(unpackSnorm2x16(floatBitsToUint(record.y)));
}

#endif
