/**
 * What every pass of a scene frame reads of the frame: the camera as
 * push constants (`camera`), the frame block (`treeFrame`), a pixel's
 * camera ray, and the normal's octahedral folding the hits use.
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

/**
 * Return the block's turn, 0 to 3: which pixel of each 2 by 2 block the
 * shadow and specular passes trace in this frame at half rate.
 */
uint blockTurn() {
	return (camera.flags >> turnShift) & 3u;
}

#endif
