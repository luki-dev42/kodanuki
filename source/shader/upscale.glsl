/**
 * The upscale pass's tuning and its colour helpers (`upscale.comp`,
 * described in `viewer/passes.h`). Its weights, boxes and blends work in
 * Karis's reversible tonemap and in YCoCg, so a bright highlight neither
 * rings nor drags its neighbours.
 */
#ifndef UPSCALE_GLSL
#define UPSCALE_GLSL

/**
 * This frame's samples weigh exp(-upscaleSharp d^2) where the history
 * holds, d in shown pixels.
 */
const float upscaleSharp = 8.0;

/**
 * This frame's share where a sample lands on a still pixel: this times
 * its samples' weight.
 */
const float upscaleAlpha = 0.5;

/**
 * This frame's share as the history moved `upscaleFast` shown pixels.
 */
const float upscaleAlphaFast = 1.0;

/**
 * This frame's least share: a still pixel's history is renewed a little
 * every frame.
 */
const float upscaleAlphaLeast = 0.00001;

/**
 * The share of this frame upsampled a moving pixel takes on top, so the
 * pixels no sample hit move on too.
 */
const float upscaleAlphaMoving = 0.15;

/**
 * A still pixel's share while the camera settles (`settleFlag`): its own
 * sample replaces the moving frames' resampled history.
 */
const float upscaleAlphaSettle = 1.0;

/**
 * How far, in shown pixels, the history moved at full speed.
 */
const float upscaleFast = 8.0;

/**
 * The colour box of a moving pixel: the 3 by 3's mean, give or take this
 * many deviations.
 */
const float upscaleClamp = 1.25;

/**
 * The colour box of a still pixel: this many deviations.
 */
const float upscaleClampStill = 2.5;

/**
 * After how many frames of a still camera on a scene that does not
 * change the history is kept whatever the depths and no longer
 * clipped: the jittered samples of an edge or a mirrored detail then
 * settle rather than drop or clip it each frame.
 */
const uint upscaleUnclipped = 16u;

/**
 * How far, in shown pixels, the history may move and still count as
 * still.
 */
const float upscaleStill = 1.0;

/**
 * The share of a point's distance by which the history's may differ and
 * still hold.
 */
const float upscaleDepth = 0.03;

/**
 * A miss's distance in the history (rgba16f's largest is 65504).
 */
const float skyDistance = 60000.0;

/**
 * The drawn pixels a side a workgroup of 16 by 16 shown pixels reads:
 * its 8 by 8 and `tileMargin` about them.
 */
const int tileSide = 12;

/**
 * The drawn pixels a workgroup's tile reads past its own on each side,
 * for a 3 by 3's reach and the jitter's half pixel.
 */
const int tileMargin = 2;

/**
 * Return a colour in Karis's reversible tonemap, its channels capped at
 * 60000 first (an overflowed sample would give not a number).
 *
 * @param c The linear colour.
 */
vec3 tonemapped(vec3 c) {
	const vec3 capped = min(c, vec3(60000.0));
	return capped / (1.0 + max(capped.r, max(capped.g, capped.b)));
}

/**
 * Return a tonemapped colour linear again.
 *
 * @param c The tonemapped colour.
 */
vec3 untonemapped(vec3 c) {
	return c / max(1.0 - max(c.r, max(c.g, c.b)), 1e-4);
}

/**
 * Return a colour in YCoCg.
 *
 * @param c The colour.
 */
vec3 ycocg(vec3 c) {
	return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

/**
 * Return a YCoCg colour in RGB.
 *
 * @param c The YCoCg colour.
 */
vec3 fromYcocg(vec3 c) {
	return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

/**
 * Return Catmull-Rom's kernel at a distance (its support is 2 each
 * way).
 *
 * @param t The distance.
 */
float catmullRom(float t) {
	const float a = abs(t);
	return a < 1.0 ? (1.5 * a - 2.5) * a * a + 1.0 : (a < 2.0 ? ((-0.5 * a + 2.5) * a - 4.0) * a + 2.0 : 0.0);
}

/**
 * Return a colour rounded to the nearest half float, so an rgba16f
 * store (which truncates on some devices) keeps it exactly: a still
 * pixel's history, taken again each frame, does not sink an ulp a
 * frame. Values under a half's normals round alike.
 *
 * @param c The colour.
 */
vec3 nearestHalf(vec3 c) {
	return uintBitsToFloat((floatBitsToUint(c) + 0x1000u) & ~0x1fffu);
}

#endif
