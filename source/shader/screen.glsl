/**
 * A camera's screen, for a pass that looks back at last frame's (the
 * upscale pass): where a direction from the eye meets it, in its
 * pixels. A jittered camera's forward leans by the jitter, and its
 * right.w and up.w hold the jitter in its pixels (`CameraBlock`).
 */
#ifndef SCREEN_GLSL
#define SCREEN_GLSL

/**
 * The parts of a camera's screen alike for every direction: the normals
 * of the planes through two of its axes and the axes' depths through
 * them. A pass makes it once and each lane only `screenIn()`.
 */
struct ScreenFrame {
	/**
	 * right x up.
	 */
	vec3 rightUp;
	/**
	 * up x forward.
	 */
	vec3 upForward;
	/**
	 * forward x right.
	 */
	vec3 forwardRight;
	/**
	 * forward . rightUp, right . upForward, up . forwardRight.
	 */
	vec3 depths;
};

/**
 * Return the screen of a camera's axes (forward, right and up as
 * `CameraBlock` holds them).
 *
 * @param forward The camera's forward.
 * @param right The camera's right.
 * @param up The camera's up.
 */
ScreenFrame screenFrame(vec3 forward, vec3 right, vec3 up) {
	const vec3 rightUp      = cross(right, up);
	const vec3 upForward    = cross(up, forward);
	const vec3 forwardRight = cross(forward, right);
	return ScreenFrame(rightUp, upForward, forwardRight, vec3(dot(forward, rightUp), dot(right, upForward), dot(up, forwardRight)));
}

/**
 * Return where a direction from the eye meets a camera's screen, in its
 * pixels (a pixel's centre at +0.5), split along its three axes, so a
 * leaning forward is exact too; far off the screen where it points
 * back.
 *
 * @param frame The camera's screen.
 * @param along The direction.
 * @param size The screen's size in pixels.
 */
vec2 screenIn(ScreenFrame frame, vec3 along, vec2 size) {
	const float depth = dot(along, frame.rightUp) / frame.depths.x;
	if (depth <= 1e-6) {
		return vec2(-1e9);
	}
	const vec2 screen = vec2(dot(along, frame.upForward) / frame.depths.y, dot(along, frame.forwardRight) / frame.depths.z) / depth;
	return vec2(0.5 * (screen.x + 1.0), 0.5 * (1.0 - screen.y)) * size;
}

/**
 * A camera's axes as `CameraBlock` holds them, and its frame's size.
 */
struct CameraAxes {
	/**
	 * The forward, leaning by the jitter.
	 */
	vec4 forward;
	/**
	 * The right, w the jitter's x in pixels.
	 */
	vec4 right;
	/**
	 * The up, w the jitter's y in pixels.
	 */
	vec4 up;
	/**
	 * The frame's size in pixels.
	 */
	vec2 size;
};

/**
 * Return a jittered camera's forward without its jitter.
 *
 * @param axes The camera's axes.
 */
vec3 unjitteredForward(CameraAxes axes) {
	return axes.forward.xyz - (2.0 * axes.right.w / axes.size.x) * axes.right.xyz + (2.0 * axes.up.w / axes.size.y) * axes.up.xyz;
}

#endif
