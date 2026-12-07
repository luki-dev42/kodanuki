#pragma once

#include "sdf/scene.h"

#include <array>
#include <vector>

namespace kodanuki::viewer {

/**
 * Return a scene's sky as the passes read it (`skyBinding`): the
 * coefficients of the light it sheds on a surface, the share of its
 * sun's power that comes through, then its map.
 *
 * Every texel is the renderer's own sky along the texel's centre, with
 * every feature the scene turns on (`skyColourAt()`), its sun's disc
 * left out; the coefficients are the map's light projected onto the
 * nine spherical harmonics and turned by a cosine into what a white
 * diffuse surface sends. The sun's share is what the features let
 * reach the scene's camera of the first sun or directional light
 * (`lampAt()`), 1 where there is none.
 *
 * @param file The scene file.
 * @param threads How many threads the clouds' table is built on.
 */
std::vector<std::array<float, 4>> bakedSky(const SceneFile& file, int threads);

}
