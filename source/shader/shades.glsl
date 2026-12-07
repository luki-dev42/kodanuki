/**
 * A hit's shades: the shadow pass's visibility averaged over the drawn
 * pixels around it, and with upscaling kept over frames
 * (`shadesBinding`), where last frame's stand for a hit through last
 * frame's camera. The shadow pass reads how many frames saw a hit, the
 * shades pass blends into them. Declare `hits` and `visibility` first.
 */
#ifndef SHADES_GLSL
#define SHADES_GLSL

#include "frame.glsl"
#include "screen.glsl"

layout(binding = shadesBinding, rgba16f) uniform readonly image2D lastShades;

/**
 * Below how many frames seen a hit is young: its shadow rays are
 * `youngRays` and its shades average its 5 by 5 drawn pixels rather
 * than its 3 by 3.
 */
const float shadeYoung = 4.0;

/**
 * How many rays of each kind a young hit (seen in fewer than
 * `shadeYoung` frames) traces; an older one traces one.
 */
const uint youngRays = 4u;

/**
 * One of a hit's lamp rays that sees through, as the shadow pass counts
 * them: the sun's and the lamp's counts share a word, the lamp's in its
 * high half, which keeps the pass within the registers of three waves a
 * SIMD.
 */
const uint lampThrough = 0x10000u;

/**
 * Up to how many footprints past a metre a hit's sun and lamp rays walk
 * as sharp rays; beyond, as loose ones.
 */
const float sharpFootprints = 32.0;

/**
 * How far an occlusion ray reaches, as a share of its hit's distance.
 */
const float occlusionReach = 0.04;

/**
 * The farthest an occlusion ray reaches, in metres.
 */
const float occlusionLongest = 2.5;

/**
 * Under how many footprints an occlusion ray's reach is too short to
 * show: its hit counts as open without a walk.
 */
const float occlusionFootprints = 8.0;

/**
 * The share of a hit's distance by which another's may differ and still
 * stand for the same surface, in the shades' averages and history.
 */
const float shadeDepth = 0.03;

/**
 * The least cosine between a hit's normal and another's that still
 * stands for the same surface in the shades' average (37 degrees).
 */
const float shadeFacing = 0.8;

/**
 * How many deviations of a hit's shades a neighbour's may differ by and
 * still weigh in by e^-1.
 */
const float shadeDeviations = 4.0;

/**
 * How sharply a neighbour's weight falls as its normal turns from the
 * hit's: its cosine to this power.
 */
const float normalPower = 64.0;

/**
 * How far a neighbour may stand off the hit's plane, as a share of the
 * hit's distance, and still weigh in by e^-1.
 */
const float planeShare = 0.01;

/**
 * The most frames the deviation counts: the frames the running mean,
 * its newest share at least 5%, holds.
 */
const float deviationFrames = 39.0;

/**
 * Return how far a hit's shades may stray from the truth, one
 * deviation: of a running mean of frames' 3 by 3 averages of 0 or 1
 * samples, a drawn pixel's rays of a kind (`FrameBlock::lighting` w)
 * each, its mean a value; never under half a sample's. A hit no
 * frame saw yet (its shades unknown) strays as one frame's.
 *
 * @param value The mean.
 * @param frames How many frames the running mean holds, 0 where none.
 * @param shares How many share the samples: 1, or the lamps for a
 * lamp's.
 */
float deviationOf(float value, float frames, float shares) {
	const float samples = 9.0 * float(max(treeFrame.lighting.w, 1u)) * clamp(frames, 1.0, deviationFrames) / shares;
	const float kept    = clamp(value, 0.5 / samples, 1.0 - 0.5 / samples);
	return sqrt(kept * (1.0 - kept) / samples);
}

/**
 * Whether the shades are kept over frames: the shadow pass ran and the
 * frame is upscaled.
 */
bool shadesHeld() {
	return (camera.flags & shadowsFlag) != 0u && (camera.flags & litFlag) != 0u;
}

/**
 * Return where a drawn pixel's layer of the shades is.
 *
 * @param pixel The drawn pixel.
 * @param layer The layer.
 */
ivec2 shadeAt(ivec2 pixel, uint layer) {
	return pixel + ivec2(0, int(layer * camera.height));
}

/**
 * Where a hit's shades stood last frame.
 */
struct PastShades {
	/**
	 * Last frame's drawn pixel that saw the hit.
	 */
	ivec2 from;
	/**
	 * How many frames saw it, 0 where none did.
	 */
	float frames;
	/**
	 * How far it moved since, in drawn pixels.
	 */
	float moved;
};

/**
 * Return where a hit's shades stood last frame: of last frame's 2 by 2
 * drawn pixels nearest its point, the nearest whose distance is within
 * 3% of the point's.
 *
 * @param pixel The drawn pixel.
 * @param at The hit's point.
 */
PastShades pastShades(uvec2 pixel, vec3 at) {
	const CameraAxes last   = CameraAxes(camera.lastForward, camera.lastRight, camera.lastUp, vec2(uvec2(camera.lastWidth, camera.lastHeight)));
	const ScreenFrame frame = screenFrame(unjitteredForward(last), camera.lastRight.xyz, camera.lastUp.xyz);
	const vec3 along        = at - camera.lastEye.xyz;
	const vec2 seen         = screenIn(frame, along, last.size);
	const ivec2 corner      = ivec2(floor(seen - 0.5));
	const bool same         = camera.lastHeight == camera.height && (camera.flags & historyResetFlag) == 0u;
	PastShades past         = PastShades(ivec2(0), 0.0, distance(seen, vec2(pixel) + 0.5));
	float nearest           = 2.0;
	for (int k = 0; same && k < 4; ++k) {
		const ivec2 from  = corner + ivec2(k & 1, k >> 1);
		const bool inside = all(greaterThanEqual(from, ivec2(0))) && all(lessThan(from, ivec2(last.size)));
		const vec4 first  = inside ? imageLoad(lastShades, shadeAt(from, 0u)) : vec4(-1.0);
		const bool held   = first.z >= 0.0 && abs(first.z - length(along)) <= shadeDepth * length(along);
		const float apart = distance(vec2(from) + 0.5, seen);
		if (held && apart < nearest) {
			past.from   = from;
			past.frames = first.w;
			nearest     = apart;
		}
	}
	return past;
}

/**
 * This frame's least share of the shades of a hit that moved a drawn
 * pixel or more since last frame; the rest is the running mean of the
 * frames before. A hit that moved less takes the plain mean of all the
 * frames that saw it.
 */
const float shadeAlpha = 0.05;

/**
 * This frame's share of the shades of a hit that moved `shadeFast`
 * drawn pixels since last frame or more.
 */
const float shadeAlphaFast = 0.15;

/**
 * How many drawn pixels a hit moves in a frame to take `shadeAlphaFast`.
 */
const float shadeFast = 8.0;

/**
 * The most frames seen a hit's shades count.
 */
const float shadeFrames = 2048.0;

/**
 * Return this frame's least share of a hit's shades: none for a hit
 * that moved less than a drawn pixel, else `shadeAlpha` up to
 * `shadeAlphaFast` as it moved `shadeFast` drawn pixels.
 *
 * @param past Where its shades stood last frame.
 */
float leastShare(PastShades past) {
	return past.moved < 1.0 ? 0.0 : mix(shadeAlpha, shadeAlphaFast, min(past.moved / shadeFast, 1.0));
}

/**
 * Return how many frames a hit's shades count after this one: one more,
 * at most as many as its least share leaves room for.
 *
 * @param past Where its shades stood last frame.
 */
float framesAfter(PastShades past) {
	const float least = leastShare(past);
	return min(past.frames + 1.0, least > 0.0 ? 1.0 / least : shadeFrames);
}

/**
 * A hit's shades: how much it sees of the sun, the sky and each lamp.
 */
struct Shades {
	/**
	 * The sun's visibility, 1 lit, 0 shadowed.
	 */
	float sun;
	/**
	 * How open the sky is around it, 1 open, 0 closed.
	 */
	float open;
	/**
	 * How much of each lamp it sees, 1 all, 0 none.
	 */
	float lamps[maxLamps];
};

/**
 * Return the layer of the shades that holds a lamp's share, in channel
 * lamp % 4.
 *
 * @param lamp The lamp.
 */
uint lampLayer(uint lamp) {
	return 1u + lamp / 4u;
}

/**
 * Return how many layers of the shades the scene's lamps fill, the
 * first included.
 */
uint usedLayers() {
	return 1u + (treeFrame.lighting.x + 3u) / 4u;
}

/**
 * Return a hit's shades where no ray looked: lit, open, every lamp seen.
 */
Shades unshaded() {
	return Shades(1.0, 1.0, allSeen());
}

/**
 * Return a hit's shades where every alike pixel about it is unknown (its
 * rays stopped at nodes not built yet): the sun's share -1.
 */
Shades unknownShades() {
	return Shades(-1.0, 1.0, allSeen());
}

/**
 * Return whether a hit's shades are known (not `unknownShades()`).
 *
 * @param shades The shades.
 */
bool knownShades(Shades shades) {
	return shades.sun >= 0.0;
}

/**
 * Return the shades of a stand-in's hit (`standInMaterial`), which the
 * history and the denoise leave out: lit and open, no lamp seen (no
 * light is added that no ray saw).
 */
Shades standInShades() {
	Shades shades = unshaded();
	for (uint k = 0u; k < maxLamps; ++k) {
		shades.lamps[k] = 0.0;
	}
	return shades;
}

/**
 * Return shades as a hit is lit by them: lit and open with no lamp seen
 * where unknown (`standInShades()`), a lamp no ray traced unseen (no
 * light is added that no ray saw).
 *
 * @param shades The shades.
 */
Shades litShades(Shades shades) {
	if (!knownShades(shades)) {
		return standInShades();
	}
	for (uint k = 0u; k < maxLamps; ++k) {
		shades.lamps[k] = shades.lamps[k] < 0.0 ? 0.0 : shades.lamps[k];
	}
	return shades;
}

/**
 * Return whether another drawn pixel's hit is alike a hit, so that their
 * visibility averages: its distance within `shadeDepth` of the hit's,
 * its normal within `shadeFacing` of the hit's.
 *
 * @param other The other pixel's hit record.
 * @param record The hit's record.
 * @param n The hit's normal.
 */
bool alikeHit(vec4 other, vec4 record, vec3 n) {
	return abs(other.x - record.x) < shadeDepth * record.x && dot(recordNormal(other), n) > shadeFacing;
}

/**
 * Return a hit's shades from the shadow pass's visibility at the drawn
 * pixels about it whose hits are alike (`alikeHit()`), each weighed by
 * its rays, a lamp by those that traced it (-1 where none did); a
 * pixel whose rays stopped at a node not built yet weighs nothing, and
 * `unknownShades()` where nothing weighs; `unshaded()` without the
 * shadow pass.
 *
 * @param pixel The drawn pixel.
 * @param record The hit's record.
 * @param reach How many drawn pixels each way the average reaches.
 */
Shades shadesAround(uvec2 pixel, vec4 record, int reach) {
	if ((camera.flags & shadowsFlag) == 0u) {
		return unshaded();
	}
	const vec3 n = recordNormal(record);
	vec3 sum     = vec3(0.0);
	vec2 lamps[maxLamps];
	for (uint k = 0u; k < maxLamps; ++k) {
		lamps[k] = vec2(0.0);
	}
	const int side = 2 * reach + 1;
	for (int j = 0; j < side * side; ++j) {
		const ivec2 near = clamp(ivec2(pixel) + ivec2(j % side - reach, j / side - reach), ivec2(0), ivec2(camera.width - 1u, camera.height - 1u));
		const vec4 other = imageLoad(hits, near);
		if (alikeHit(other, record, n)) {
			const vec4 seen   = imageLoad(visibility, near);
			const uint traced = uint(seen.z);
			const float rays  = float(traced / maxLamps);
			sum += vec3(seen.yx, 1.0) * rays;
			lamps[traced % maxLamps] += vec2(seen.w, 1.0) * rays;
		}
	}
	if (sum.z <= 0.0) {
		return unknownShades();
	}
	Shades shades = Shades(sum.y / sum.z, sum.x / sum.z, allSeen());
	for (uint k = 0u; k < treeFrame.lighting.x; ++k) {
		shades.lamps[k] = lamps[k].y > 0.0 ? lamps[k].x / lamps[k].y : -1.0;
	}
	return shades;
}

/**
 * Return a hit's shades blended into last frame's at its point: the
 * mean of the frames that saw it, this frame taking at least its least
 * share; this frame's alone where no frame did (`litShades()`).
 * Unknown shades, and a lamp no ray traced, leave last frame's as they
 * were.
 *
 * @param now This frame's shades.
 * @param past Where its shades stood last frame.
 */
Shades heldShades(Shades now, PastShades past) {
	if (past.frames <= 0.0) {
		return litShades(now);
	}
	const float alpha = knownShades(now) ? max(1.0 / (past.frames + 1.0), leastShare(past)) : 0.0;
	const vec4 first  = imageLoad(lastShades, shadeAt(past.from, 0u));
	Shades held       = now;
	held.sun          = mix(first.x, now.sun, alpha);
	held.open         = mix(first.y, now.open, alpha);
	for (uint k = 0u; k < treeFrame.lighting.x; k += 4u) {
		const vec4 lamps = imageLoad(lastShades, shadeAt(past.from, lampLayer(k)));
		for (uint j = 0u; j < 4u; ++j) {
			held.lamps[k + j] = mix(lamps[j], now.lamps[k + j], now.lamps[k + j] < 0.0 ? 0.0 : alpha);
		}
	}
	return held;
}

#endif
