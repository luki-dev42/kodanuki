#pragma once

#include "core/batch.h"
#include "sdf/scene.h"

namespace kodanuki {

/**
 * The camera, worked out for a frame of a given size.
 *
 * The film sits at distance one ahead of the eye. Its half height is
 * reach and its half width is reach times aspect.
 */
struct Lens {
	/**
	 * The middle of the lens.
	 */
	math::Vector eye;
	/**
	 * The unit view direction.
	 */
	math::Vector forward;
	/**
	 * The unit direction to the film's right.
	 */
	math::Vector right;
	/**
	 * The unit direction to the film's top.
	 */
	math::Vector up;
	/**
	 * The tangent of half the vertical field of view.
	 */
	double reach;
	/**
	 * The width over the height.
	 */
	double aspect;
	/**
	 * The radius of the lens, zero for a pinhole.
	 */
	double aperture;
	/**
	 * The distance in focus: the camera's, or the target's distance
	 * where the camera gives none.
	 */
	double focus;
	/**
	 * The frame's width in pixels.
	 */
	int width;
	/**
	 * The frame's height in pixels.
	 */
	int height;
};

/**
 * Work out the lens of a scene's camera for a frame size.
 *
 * @param camera The camera.
 * @param render The frame size.
 */
Lens lensOf(const Camera& camera, const Render& render);

/**
 * Return the camera ray through a film point from the lens's middle;
 * pixelRay() where the point is a pixel's middle.
 *
 * @param lens The lens.
 * @param x The film point's column, in pixels from the left.
 * @param y The film point's row, in pixels from the top.
 */
Ray filmRay(const Lens& lens, double x, double y);

} // namespace kodanuki
