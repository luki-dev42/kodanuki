/**
 * Return a linear share encoded for the screen by a plain 1/2.2 power,
 * as kodanuki's pictures are (`displayed()`, shared/image.h), not the
 * sRGB curve; the share is clamped to [0, 1] first, and not a number
 * gives 0.
 *
 * @param linear The linear share.
 */
float encodedShare(float linear) {
	return pow(clamp(linear, 0.0, 1.0), 1.0 / 2.2);
}

/**
 * Return the 8 by 8 Bayer matrix's threshold at a pixel, in (-0.5, 0.5):
 * the bit-reversed interleave of x ^ y and y.
 *
 * @param pixel The pixel.
 */
float bayerThreshold(uvec2 pixel) {
	const uint x     = pixel.x & 7u;
	const uint y     = pixel.y & 7u;
	const uint v     = x ^ y;
	const uint index = ((v & 1u) << 5) | ((y & 1u) << 4) | ((v & 2u) << 2) | ((y & 2u) << 1) | ((v & 4u) >> 1) | ((y & 4u) >> 2);
	return (float(index) + 0.5) / 64.0 - 0.5;
}

/**
 * Return a linear colour bent through kodanuki's filmic curve
 * (Narkowicz's fit, saturating at 16, as `displayed()` in
 * shared/image.h): highlights rolled off, mid tones lifted. A negative
 * value or one that is not a number gives 0.
 *
 * @param exposed The linear colour.
 */
vec3 filmicCurve(vec3 exposed) {
	const vec3 positive = max(exposed, vec3(0.0));
	const vec3 bent     = positive * (2.51 * positive + 0.03) / (positive * (2.43 * positive + 0.59) + 0.14);
	return mix(bent, vec3(2.51 / 2.43), greaterThanEqual(positive, vec3(16.0)));
}

/**
 * The flag of `shownLevels()` that rounds without the dither.
 */
const uint plainFlag = 1u;

/**
 * The flag of `shownLevels()` that bends the colour through the filmic
 * curve rather than clamping it.
 */
const uint filmicFlag = 2u;

/**
 * Return a linear colour as the screen's 8-bit levels divided by 255,
 * for an rgba8 unorm store: graded, encoded, and rounded with an
 * ordered dither of half a level, so a smooth gradient (a sky, a
 * pawn's stem) does not step a level every few pixels.
 *
 * @param linear The linear colour.
 * @param pixel The pixel, which picks the dither's threshold.
 * @param flags `plainFlag` and `filmicFlag`, or'ed.
 */
vec4 shownLevels(vec3 linear, uvec2 pixel, uint flags) {
	const float offset = (flags & plainFlag) != 0u ? 0.0 : bayerThreshold(pixel);
	const vec3 graded  = (flags & filmicFlag) != 0u ? filmicCurve(linear) : linear;
	const vec3 levels  = vec3(encodedShare(graded.r), encodedShare(graded.g), encodedShare(graded.b)) * 255.0;
	return vec4(clamp(floor(levels + offset + 0.5), 0.0, 255.0) / 255.0, 1.0);
}

/**
 * Return a linear colour as `shownLevels()` does, graded by a scene's
 * grade: its exposure, then its curve.
 *
 * @param linear The linear colour.
 * @param pixel The pixel, which picks the dither's threshold.
 * @param grade The frame block's grade: the exposure, 1 for the filmic
 * curve.
 */
vec4 gradedLevels(vec3 linear, uvec2 pixel, vec4 grade) {
	return shownLevels(linear * grade.x, pixel, grade.y > 0.5 ? filmicFlag : 0u);
}
