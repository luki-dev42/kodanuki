/**
 * What the passes that shade a hit read besides the frame: the scene's
 * materials and ramps, the sun's visibility at the camera's hits, and
 * the sky baked from the scene (`skyBinding`); and the shading of a
 * surface as the renderer's materials have it, one bounce: a matte's
 * Lambert, a plastic's body under a GGX coat of index 1.5, a metal's
 * GGX with Schlick's Fresnel from its colour, and a glow. Include
 * `frame.glsl` first.
 */
#ifndef SHADING_GLSL
#define SHADING_GLSL

layout(std430, binding = materialsBinding) readonly buffer Materials {
	MaterialRecord materials[];
};

layout(std430, binding = stopsBinding) readonly buffer Stops {
	vec4 stops[];
};

layout(std430, binding = skyBinding) readonly buffer Sky {
	vec4 sky[];
};

layout(binding = visibilityBinding, rgba16f) uniform readonly image2D visibility;

/**
 * The colour a stand-in (a node not built yet) shows.
 */
const vec3 standInAlbedo = vec3(0.35, 0.3, 0.38);

/**
 * Return whether a material is one of the scene's glasses.
 *
 * @param material The material.
 */
bool isGlass(uint material) {
	return material < treeFrame.flags.w && materials[material].kind == glassKind;
}

/**
 * How many faces of glass a refracted path crosses at most.
 */
const uint glassInterfaces = 4u;

/**
 * The power of the cosine between the faces a refracted path enters and
 * leaves a glass by that weighs its end's own sun ray against the
 * glass's visibility: behind a pane the end is lit as it is, behind a
 * curved glass (which gathers the light it bends) as the glass is.
 */
const float glassBend = 8.0;

/**
 * How many lamps a mirrored or refracted path's end traces a ray
 * toward: the strongest there (`lampStrength()`); the others it takes
 * as seen, so its cost does not grow with the lamps. Two keep a room
 * with a lamp shut in a box dark where one leaks the shut-in lamp;
 * more gain little.
 */
const uint pathLamps = 2u;

/**
 * The roughness below which a metal mirrors a traced ray, the
 * renderer's bound for a sharp metal.
 */
const float mirrorRoughness = 0.25;

/**
 * Return whether a material mirrors a traced ray: a metal smoother than
 * `mirrorRoughness`.
 *
 * @param material The material.
 */
bool isMirror(uint material) {
	return material < treeFrame.flags.w && materials[material].kind == metalKind && materials[material].albedo.w < mirrorRoughness;
}

/**
 * The roughness below which a traced mirror's ray brings the sphere and
 * quad lamps it meets, rather than its gloss spreading them.
 */
const float lampMirrorRoughness = 0.1;

/**
 * Return whether a material's traced mirror ray brings the sphere and
 * quad lamps: a mirror smoother than `lampMirrorRoughness`.
 *
 * @param material The material.
 */
bool mirrorsLamps(uint material) {
	return isMirror(material) && materials[material].albedo.w < lampMirrorRoughness;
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
 * Return the sky map's texel at a column and a row.
 *
 * @param column The column, wrapped into the map.
 * @param row The row, within the map.
 */
vec3 skyTexel(int column, int row) {
	return sky[skyMapStart + uint(row) * skyWidth + uint((column + int(skyWidth)) % int(skyWidth))].xyz;
}

/**
 * Return the sky seen along a direction, without the sun: the sky map
 * read between its four nearest texels.
 *
 * @param d The direction, unit.
 */
vec3 skySeen(vec3 d) {
	const float z       = clamp(d.z, -1.0, 1.0);
	const float bearing = d.x == 0.0 && d.y == 0.0 ? 0.0 : atan(d.y, d.x);
	const float x       = (bearing / (2.0 * pi) + 0.5) * float(skyWidth) - 0.5;
	const float y       = clamp((0.5 + 0.5 * sign(z) * sqrt(abs(z))) * float(skyHeight) - 0.5, 0.0, float(skyHeight - 1u));
	const int column    = int(floor(x));
	const int row       = min(int(y), int(skyHeight) - 2);
	const vec3 lower    = mix(skyTexel(column, row), skyTexel(column + 1, row), x - float(column));
	const vec3 upper    = mix(skyTexel(column, row + 1), skyTexel(column + 1, row + 1), x - float(column));
	return mix(lower, upper, y - float(row));
}

/**
 * Return the sun's power as it reaches the scene through the sky: what
 * a surface facing it receives.
 */
vec3 sunPower() {
	return treeFrame.sunPower.xyz * sky[skyShapeCount].xyz;
}

/**
 * Return the sun's disc seen along a direction: the radiance its power
 * spreads over the disc within its half angle, nothing outside it or
 * for a sun that shows no disc.
 *
 * @param d The direction, unit.
 */
vec3 sunDisc(vec3 d) {
	return dot(d, treeFrame.sun.xyz) > cos(treeFrame.sun.w) ? sunPower() * treeFrame.sunPower.w : vec3(0.0);
}

/**
 * Return the light of the sky around a white diffuse surface facing
 * along a normal: the sky's coefficients summed at it.
 *
 * @param n The normal, unit.
 */
vec3 ambientLight(vec3 n) {
	const float shape[9] = float[9](0.282095, 0.488603 * n.y, 0.488603 * n.z, 0.488603 * n.x, 1.092548 * n.x * n.y, 1.092548 * n.y * n.z, 0.315392 * (3.0 * n.z * n.z - 1.0), 1.092548 * n.x * n.z, 0.546274 * (n.x * n.x - n.y * n.y));
	vec3 light           = vec3(0.0);
	for (uint k = 0u; k < skyShapeCount; ++k) {
		light += sky[k].xyz * shape[k];
	}
	return max(light, vec3(0.0));
}

/**
 * A point of a surface as the shading sees it.
 */
struct SurfaceSpot {
	/**
	 * The point in the world.
	 */
	vec3 at;
	/**
	 * The normal, unit, facing the eye.
	 */
	vec3 normal;
	/**
	 * The unit direction toward the eye.
	 */
	vec3 view;
	/**
	 * The colour at the point, linear.
	 */
	vec3 albedo;
	/**
	 * The material, or a material the scene does not hold for a matte
	 * stand-in.
	 */
	uint material;
	/**
	 * The sun's visibility, 1 lit, 0 shadowed.
	 */
	float lit;
	/**
	 * How much of each lamp it sees, 1 all, 0 none.
	 */
	float lamps[maxLamps];
	/**
	 * How open the sky is around it, 1 open, 0 closed: the share of the
	 * sky's light it takes.
	 */
	float open;
	/**
	 * The light a traced mirror ray brought, w 1 where one was traced
	 * (else the sky map stands in).
	 */
	vec4 reflected;
};

/**
 * The light one lamp sends toward a point.
 */
struct Lamplight {
	/**
	 * The unit direction toward the lamp.
	 */
	vec3 toward;
	/**
	 * What a surface facing the lamp would receive.
	 */
	vec3 arriving;
	/**
	 * The lamp's angular radius seen from the point, radians.
	 */
	float spread;
	/**
	 * What the surface receives, its cosine included.
	 */
	vec3 falling;
};

/**
 * How much of the light a plastic's coat lets through to its body and
 * back, the renderer's coating with a lossless coat: one less the
 * coat's mean reflectance.
 */
const float plasticBody = 0.914;

/**
 * Return the Fresnel reflectance of a smooth dielectric interface.
 *
 * @param facing The cosine between the ray and the normal.
 * @param ratio The ratio of the indices, the side left over the side
 * entered.
 */
float dielectric(float facing, float ratio) {
	const float leftover = 1.0 - ratio * ratio * (1.0 - facing * facing);
	if (leftover <= 0.0) {
		return 1.0;
	}
	const float onward        = sqrt(leftover);
	const float perpendicular = (ratio * facing - onward) / (ratio * facing + onward);
	const float parallel      = (ratio * onward - facing) / (ratio * onward + facing);
	return 0.5 * (perpendicular * perpendicular + parallel * parallel);
}

/**
 * Return the GGX facet distribution, as the renderer's microfacets.
 *
 * @param cosine The cosine between the facet and the normal.
 * @param width The facets' width, the roughness squared.
 */
float facetDistribution(float cosine, float width) {
	const float squared = width * width;
	const float lower   = cosine * cosine * (squared - 1.0) + 1.0;
	return cosine > 0.0 ? squared / (pi * lower * lower) : 0.0;
}

/**
 * Return the height-correlated Smith visibility, the masking over four
 * times both cosines.
 *
 * @param leaving The cosine toward the eye.
 * @param arriving The cosine toward the light.
 * @param width The facets' width.
 */
float smithVisibility(float leaving, float arriving, float width) {
	const float squared = width * width;
	const float total   = arriving * sqrt(squared + (1.0 - squared) * leaving * leaving) + leaving * sqrt(squared + (1.0 - squared) * arriving * arriving);
	return total > 0.0 ? 0.5 / total : 0.0;
}

/**
 * Return the share of the sky a glossy surface reflects, its Fresnel
 * averaged over its lobe (Karis's fit), for a reflectance face on.
 *
 * @param faceOn The reflectance face on.
 * @param roughness The roughness.
 * @param leaving The cosine toward the eye.
 */
vec3 glossyShare(vec3 faceOn, float roughness, float leaving) {
	const vec4 r      = roughness * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
	const float a     = min(r.x * r.x, exp2(-9.28 * leaving)) * r.x + r.y;
	const vec2 scaled = vec2(-1.04, 1.04) * a + r.zw;
	return faceOn * scaled.x + scaled.y;
}

/**
 * Return a material's kind, a matte for one the scene does not hold.
 *
 * @param material The material.
 */
uint kindOf(uint material) {
	return material < treeFrame.flags.w ? materials[material].kind : 0u;
}

/**
 * Return a material's roughness, 1 for one the scene does not hold.
 *
 * @param material The material.
 */
float roughnessOf(uint material) {
	return material < treeFrame.flags.w ? materials[material].albedo.w : 1.0;
}

/**
 * Return the light a lamp's light leaves a surface with toward the eye
 * by the gloss of a plastic's coat or a metal: GGX with the lobe
 * widened by the lamp's spread.
 *
 * @param spot The surface.
 * @param light The lamp's light.
 */
vec3 glossFrom(SurfaceSpot spot, Lamplight light) {
	const uint kind        = kindOf(spot.material);
	const float leaving    = max(dot(spot.normal, spot.view), 1e-4);
	const float arriving   = dot(spot.normal, light.toward);
	const float roughness  = roughnessOf(spot.material);
	const float width      = clamp(roughness * roughness + 0.5 * light.spread, 5e-3, 1.0);
	const vec3 facet       = normalize(spot.view + light.toward);
	const float onto       = max(dot(spot.view, facet), 0.0);
	const vec3 metalFace   = spot.albedo + (1.0 - spot.albedo) * pow(1.0 - onto, 5.0);
	const vec3 reflectance = kind == metalKind ? metalFace : vec3(dielectric(onto, 1.0 / 1.5));
	if (arriving <= 0.0 || (kind != plasticKind && kind != metalKind)) {
		return vec3(0.0);
	}
	return reflectance * facetDistribution(dot(spot.normal, facet), width) * smithVisibility(leaving, arriving, width) * arriving * light.arriving;
}

/**
 * Return the light a lamp's light leaves a surface with toward the eye:
 * a matte's or a plastic's body, and the gloss.
 *
 * @param spot The surface.
 * @param light The lamp's light.
 */
vec3 litBy(SurfaceSpot spot, Lamplight light) {
	const uint kind  = kindOf(spot.material);
	const float body = kind == plasticKind ? plasticBody : (kind == metalKind ? 0.0 : 1.0);
	return spot.albedo * light.falling * (body / pi) + glossFrom(spot, light);
}

/**
 * Return the sun's light at a surface, its visibility taken in.
 *
 * @param spot The surface.
 */
Lamplight sunlightAt(SurfaceSpot spot) {
	const vec3 power = sunPower() * spot.lit;
	return Lamplight(treeFrame.sun.xyz, power, treeFrame.sun.w, power * max(dot(spot.normal, treeFrame.sun.xyz), 0.0));
}

/**
 * Return no light, for a point a lamp does not reach.
 */
Lamplight noLamplight() {
	return Lamplight(vec3(0.0, 0.0, 1.0), vec3(0.0), 0.0, vec3(0.0));
}

/**
 * Return a lamp's light at a surface toward a point of it seen from
 * the surface as a disc of a radius: what reaches a surface facing it
 * and, by the cosine, the surface.
 *
 * @param spot The surface.
 * @param offset The lamp's point from the surface's point.
 * @param shape What reaches a surface facing it, xyz, and the disc's
 * radius, w.
 */
Lamplight pointlightAt(SurfaceSpot spot, vec3 offset, vec4 shape) {
	const float distance = length(offset);
	const vec3 toward    = offset / max(distance, 1e-6);
	const float spread   = asin(min(shape.w / max(distance, 1e-6), 1.0));
	return Lamplight(toward, shape.xyz, spread, shape.xyz * max(dot(spot.normal, toward), 0.0));
}

/**
 * Return what a parallelogram lamp of radiance one sheds on a surface,
 * by Lambert's formula for a polygon (unclipped by the horizon).
 *
 * @param spot The surface.
 * @param lamp The lamp, a quad lit on the surface's side.
 */
float quadIrradiance(SurfaceSpot spot, LampRecord lamp) {
	const vec3 corner  = lamp.at.xyz - spot.at;
	const vec3 near[4] = vec3[4](normalize(corner), normalize(corner + lamp.along.xyz), normalize(corner + lamp.along.xyz + lamp.across.xyz), normalize(corner + lamp.across.xyz));
	float sum          = 0.0;
	for (uint k = 0u; k < 4u; ++k) {
		const vec3 a    = near[k];
		const vec3 b    = near[(k + 1u) & 3u];
		const vec3 edge = cross(a, b);
		sum += acos(clamp(dot(a, b), -1.0, 1.0)) * dot(spot.normal, edge) / max(length(edge), 1e-9);
	}
	return max(-0.5 * sum, 0.0);
}

/**
 * Return a quad's point a glossy surface mirrors best: where its mirror
 * ray meets the quad's plane, held within the quad, else its centre.
 *
 * @param spot The surface.
 * @param lamp The quad.
 */
vec3 quadMirrorPoint(SurfaceSpot spot, LampRecord lamp) {
	const vec3 facing = cross(lamp.along.xyz, lamp.across.xyz);
	const vec3 r      = reflect(-spot.view, spot.normal);
	const float t     = dot(facing, lamp.at.xyz - spot.at) / dot(facing, r);
	const vec3 centre = lamp.at.xyz + 0.5 * (lamp.along.xyz + lamp.across.xyz);
	if (!(t > 0.0)) {
		return centre;
	}
	const vec3 q  = spot.at + r * t - lamp.at.xyz;
	const float u = clamp(dot(cross(q, lamp.across.xyz), facing) / dot(facing, facing), 0.0, 1.0);
	const float v = clamp(dot(cross(lamp.along.xyz, q), facing) / dot(facing, facing), 0.0, 1.0);
	return lamp.at.xyz + u * lamp.along.xyz + v * lamp.across.xyz;
}

/**
 * Return a quad lamp's light at a surface: its gloss toward its point
 * the surface mirrors best, spread over the quad's solid angle, and
 * what it sheds by Lambert's formula.
 *
 * @param spot The surface.
 * @param lamp The quad.
 */
Lamplight quadlightAt(SurfaceSpot spot, LampRecord lamp) {
	const vec3 facing   = cross(lamp.along.xyz, lamp.across.xyz);
	const float area    = length(facing);
	const vec3 centre   = lamp.at.xyz + 0.5 * (lamp.along.xyz + lamp.across.xyz) - spot.at;
	const float squared = max(dot(centre, centre), 1e-8);
	const float tilt    = dot(facing, centre) / (area * sqrt(squared));
	if (area <= 0.0 || tilt >= 0.0) {
		return noLamplight();
	}
	const vec3 radiance = lamp.power.xyz / area;
	const float solid   = min(-tilt * area / squared, 2.0 * pi);
	const vec3 toward   = normalize(quadMirrorPoint(spot, lamp) - spot.at);
	return Lamplight(toward, radiance * solid, sqrt(solid / pi), radiance * quadIrradiance(spot, lamp));
}

/**
 * Return a lamp's light at a surface, unshadowed.
 *
 * @param spot The surface.
 * @param lamp The lamp.
 */
Lamplight lamplightAt(SurfaceSpot spot, LampRecord lamp) {
	const uint kind   = uint(lamp.power.w);
	const vec3 offset = lamp.at.xyz - spot.at;
	const float reach = max(dot(offset, offset), 1e-8);
	if (kind == directionalLamp) {
		return Lamplight(lamp.along.xyz, lamp.power.xyz, 0.0, lamp.power.xyz * max(dot(spot.normal, lamp.along.xyz), 0.0));
	}
	if (kind == quadLamp) {
		return quadlightAt(spot, lamp);
	}
	if (kind == sphereLamp && reach <= lamp.at.w * lamp.at.w) {
		return noLamplight();
	}
	return pointlightAt(spot, offset, vec4(lamp.power.xyz / reach, kind == sphereLamp ? lamp.at.w : 0.0));
}

/**
 * Return roughly how much light a lamp sheds on a surface, unshadowed,
 * to rank the lamps: its power over the squared distance to its centre
 * (a directional lamp's power), by the cosine toward the centre; 0 for
 * a lamp behind it.
 *
 * @param lamp The lamp.
 * @param at The surface's point in the world.
 * @param n The surface's normal, unit.
 */
float lampStrength(LampRecord lamp, vec3 at, vec3 n) {
	const uint kind   = uint(lamp.power.w);
	const vec3 centre = kind == quadLamp ? lamp.at.xyz + 0.5 * (lamp.along.xyz + lamp.across.xyz) : lamp.at.xyz;
	const vec3 offset = kind == directionalLamp ? lamp.along.xyz : centre - at;
	const float reach = kind == directionalLamp ? 1.0 : max(dot(offset, offset), 1e-8);
	return (lamp.power.x + lamp.power.y + lamp.power.z) * max(dot(n, offset), 0.0) / (reach * max(length(offset), 1e-6));
}

/**
 * Return the radiance of the nearest sphere or quad lamp a ray meets
 * before a distance, w 1 where it meets one.
 *
 * @param origin The ray's origin in the world.
 * @param direction The ray's direction, unit.
 * @param limit How far the ray goes.
 */
vec4 lampSeen(vec3 origin, vec3 direction, float limit) {
	vec4 seen   = vec4(0.0);
	float least = limit;
	for (uint k = 0u; k < treeFrame.lighting.x; ++k) {
		const LampRecord lamp = treeFrame.lamps[k];
		const uint kind       = uint(lamp.power.w);
		const vec3 offset     = origin - lamp.at.xyz;
		const vec3 facing     = cross(lamp.along.xyz, lamp.across.xyz);
		const float along     = dot(offset, direction);
		const float under     = along * along - dot(offset, offset) + lamp.at.w * lamp.at.w;
		const float leaning   = dot(facing, direction);
		const float t         = kind == sphereLamp ? -along - sqrt(max(under, 0.0)) : dot(facing, -offset) / leaning;
		const vec3 q          = offset + direction * t;
		const float u         = dot(cross(q, lamp.across.xyz), facing) / dot(facing, facing);
		const float v         = dot(cross(lamp.along.xyz, q), facing) / dot(facing, facing);
		const bool sphere     = kind == sphereLamp && under > 0.0 && lamp.at.w > 0.0;
		const bool quad       = kind == quadLamp && leaning < 0.0 && u >= 0.0 && u <= 1.0 && v >= 0.0 && v <= 1.0;
		if ((sphere || quad) && t > 0.0 && t < least) {
			least = t;
			seen  = vec4(lamp.power.xyz / (sphere ? pi * lamp.at.w * lamp.at.w : length(facing)), 1.0);
		}
	}
	return seen;
}

/**
 * Return the light a glossy surface mirrors besides the lamps: the
 * traced light where a mirror ray was traced, else the sky map along
 * the mirror direction, blurred toward the sky's light by the
 * roughness and taken by how open the sky is.
 *
 * @param spot The surface.
 */
vec3 mirroredSky(SurfaceSpot spot) {
	const vec3 r = reflect(-spot.view, spot.normal);
	return spot.reflected.w > 0.0 ? spot.reflected.xyz : spot.open * mix(skySeen(r), ambientLight(r), roughnessOf(spot.material));
}

/**
 * Return the light the sky leaves a surface with toward the eye: a
 * matte's or a plastic's body lit by the sky's light as open as the sky
 * is around it, and the sky the gloss mirrors.
 *
 * @param spot The surface.
 */
vec3 skylitAt(SurfaceSpot spot) {
	const uint kind       = kindOf(spot.material);
	const float leaving   = max(dot(spot.normal, spot.view), 1e-4);
	const float roughness = roughnessOf(spot.material);
	const vec3 diffuse    = spot.albedo * ambientLight(spot.normal) * spot.open;
	if (kind == plasticKind) {
		return diffuse * plasticBody + glossyShare(vec3(0.04), roughness, leaving) * mirroredSky(spot);
	}
	return kind == metalKind ? glossyShare(spot.albedo, roughness, leaving) * mirroredSky(spot) : diffuse;
}

/**
 * Return the glow a material gives off.
 *
 * @param material The material.
 */
vec3 glowOf(uint material) {
	return material < treeFrame.flags.w ? materials[material].glow.xyz : vec3(0.0);
}

/**
 * Return the light a surface sends toward the eye: its glow, the sky's
 * light, the sun's and the lamps' (but a sphere's or a quad's on a
 * traced mirror that `mirrorsLamps()`, whose ray brought them).
 *
 * @param spot The surface.
 */
vec3 surfaceLight(SurfaceSpot spot) {
	vec3 light = glowOf(spot.material) + skylitAt(spot) + litBy(spot, sunlightAt(spot));
	for (uint k = 0u; k < treeFrame.lighting.x; ++k) {
		const uint kind = uint(treeFrame.lamps[k].power.w);
		const bool seen = spot.reflected.w > 0.0 && mirrorsLamps(spot.material) && (kind == sphereLamp || kind == quadLamp);
		light += spot.lamps[k] > 0.0 && !seen ? spot.lamps[k] * litBy(spot, lamplightAt(spot, treeFrame.lamps[k])) : vec3(0.0);
	}
	return light;
}

/**
 * Return a direction turned toward the horizon, whose sky a miss that
 * passed a node not built yet shows.
 *
 * @param d The direction.
 */
vec3 horizonward(vec3 d) {
	return normalize(vec3(d.xy, 0.02));
}

#endif
