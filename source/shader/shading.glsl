/**
 * What the passes that shade a hit read besides the frame: the scene's
 * materials and ramps, the sun's visibility at the camera's hits, and
 * the sky. Include `frame.glsl` first.
 */
#ifndef SHADING_GLSL
#define SHADING_GLSL

layout(std430, binding = materialsBinding) readonly buffer Materials {
	MaterialRecord materials[];
};

layout(std430, binding = stopsBinding) readonly buffer Stops {
	vec4 stops[];
};

layout(binding = visibilityBinding, r16f) uniform readonly image2D visibility;

/**
 * Return whether a material is one of the scene's glasses.
 *
 * @param material The material.
 */
bool isGlass(uint material) {
	return material < treeFrame.flags.w && materials[material].kind == glassKind;
}

/**
 * Return the sun's visibility at a pixel's camera hit: the shadow
 * pass's, or 1 where it did not run.
 *
 * @param pixel The pixel.
 */
float sunVisibility(uvec2 pixel) {
	return (camera.flags & shadowsFlag) != 0u ? imageLoad(visibility, ivec2(pixel)).x : 1.0;
}

/**
 * Return the sky seen along a direction, without the sun: the horizon's
 * colour turning to the zenith's above it and to the ground's below.
 *
 * @param d The direction, unit.
 */
vec3 skySeen(vec3 d) {
	const float up     = clamp(d.z, -1.0, 1.0);
	const vec3 horizon = vec3(0.16, 0.17, 0.15);
	const vec3 zenith  = vec3(0.028, 0.055, 0.1);
	const vec3 above   = mix(horizon, zenith, 1.0 - exp(-max(up, 0.0) * 9.0));
	return up < 0.0 ? mix(horizon, vec3(0.05, 0.06, 0.04), min(-up * 8.0, 1.0)) : above;
}

/**
 * Return the light of the sky and the ground around a surface facing
 * along a normal.
 *
 * @param n The normal, unit.
 */
vec3 ambientLight(vec3 n) {
	return mix(vec3(0.05, 0.06, 0.04), vec3(0.1, 0.14, 0.2), 0.5 + 0.5 * n.z);
}

/**
 * Return a direction turned toward the horizon, where the haze of a far
 * hit takes its colour.
 *
 * @param d The direction.
 */
vec3 horizonward(vec3 d) {
	return normalize(vec3(d.xy, 0.02));
}

#endif
