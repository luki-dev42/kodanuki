#pragma once

#include "sdf/scene.h"
#include "shader/frame_layout.h"
#include "viewer/device.h"
#include "viewer/memory.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kodanuki::viewer {

/**
 * The scene's looks as the passes read them: a record a material, the
 * ramps' stops, the sky, and the patterns as GLSL for the light pass.
 *
 * A pattern is a distinct pair of a program and its arguments among the
 * materials, numbered in the materials' order; each becomes `float
 * patternK(vec3 p, vec3 n)`, one GLSL line a step, and `float
 * scenePattern(uint pattern, vec3 p, vec3 n)` runs pattern K. The
 * light pass reads it at the hit in its leaf's placement's space, or in
 * the world (`Leaves`).
 */
struct SceneLooks {
	/**
	 * A record a material, in the scene's order.
	 */
	std::vector<MaterialRecord> materials;
	/**
	 * The ramps' stops, each material's in turn: the linear colour, w 0.
	 */
	std::vector<std::array<float, 4>> stops;
	/**
	 * The sky as `skyBinding` holds it (`bakedSky()`).
	 */
	std::vector<std::array<float, 4>> sky;
	/**
	 * The patterns as GLSL, which define `scenePattern()`.
	 */
	std::string patterns;
};

/**
 * The buffers the materials, the stops and the sky lie in, host memory
 * kept mapped.
 */
struct LookBuffers {
	/**
	 * The material records.
	 */
	Buffer materials;
	/**
	 * The stops.
	 */
	Buffer stops;
	/**
	 * The sky.
	 */
	Buffer sky;
};

/**
 * Return the looks of a scene file.
 *
 * @param file The scene file.
 * @param threads How many threads the sky's clouds are worked out on.
 */
SceneLooks sceneLooks(const SceneFile& file, int threads);

/**
 * Return buffers holding some looks' materials, stops and sky.
 *
 * @param device The device.
 * @param looks The looks.
 */
LookBuffers createdLookBuffers(const Device& device, const SceneLooks& looks);

/**
 * Return the buffers with new looks written, each made anew where they
 * no longer fit; between frames, and the passes bound to them again.
 *
 * @param device The device.
 * @param buffers The buffers.
 * @param looks The looks.
 */
LookBuffers writtenLooks(const Device& device, const LookBuffers& buffers, const SceneLooks& looks);

/**
 * Destroy the looks' buffers, once no frame reads them.
 *
 * @param device The device.
 * @param buffers The buffers.
 */
void destroyLookBuffers(const Device& device, const LookBuffers& buffers);

/**
 * Return the SPIR-V words of the light pass with a scene's patterns.
 *
 * The light pass's source, its parts included at build time, takes the
 * patterns after it and goes to the glslc program through memory files
 * (nothing is written to disk); glslc's own messages go to stderr. No
 * words come back where glslc cannot be run or fails.
 *
 * @param patterns The patterns as GLSL (`SceneLooks::patterns`).
 */
std::vector<std::uint32_t> compiledLightWords(const std::string& patterns);

}
