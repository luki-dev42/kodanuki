/**
 * The layout of a scene frame on the GPU, shared by the GLSL of its
 * passes and the C++ that fills and binds it (`viewer/passes.cpp`,
 * `viewer/upload.cpp`, `viewer/upscale.cpp`, `viewer/looks.cpp`,
 * `viewer/sky.cpp`): the binding numbers, the camera's push constants
 * (with last frame's camera for the upscale pass), the frame block with
 * its lamps, a material's record and the sky's layout, each written
 * once.
 *
 * In C++ a binding is a `constexpr std::uint32_t` and a struct a plain
 * struct of `std::array` rows in `kodanuki::viewer`; in GLSL a `const
 * uint` and a struct of vectors. Every pass of a scene frame has the
 * same set, binding k at index k.
 */
#ifndef FRAME_LAYOUT_H
#define FRAME_LAYOUT_H

#ifdef __cplusplus
#include <array>
#include <cstdint>
#define LAYOUT_CONSTANT constexpr std::uint32_t
#define LAYOUT_UINT std::uint32_t
#define LAYOUT_FLOAT4 std::array<float, 4>
#define LAYOUT_INT4 std::array<std::int32_t, 4>
#define LAYOUT_UINT4 std::array<std::uint32_t, 4>
namespace kodanuki::viewer {
#endif
#ifndef __cplusplus
#define LAYOUT_CONSTANT const uint
#define LAYOUT_UINT uint
#define LAYOUT_FLOAT4 vec4
#define LAYOUT_INT4 ivec4
#define LAYOUT_UINT4 uvec4
#endif

/**
 * The tree's packed nodes, two uvec4 a node (PackedNode).
 */
LAYOUT_CONSTANT nodesBinding = 0;

/**
 * The surface leaves, three words each (SurfaceLeaf).
 */
LAYOUT_CONSTANT surfacesBinding = 1;

/**
 * The solid leaves, one word each (SolidLeaf).
 */
LAYOUT_CONSTANT solidsBinding = 2;

/**
 * The face runs' words.
 */
LAYOUT_CONSTANT runsBinding = 3;

/**
 * The program lists, two words each (ProgramList).
 */
LAYOUT_CONSTANT listsBinding = 4;

/**
 * The program references, two words each (ProgramReference).
 */
LAYOUT_CONSTANT referencesBinding = 5;

/**
 * The program cuts, four words each (ProgramCut).
 */
LAYOUT_CONSTANT cutsBinding = 6;

/**
 * The object slots, eight words each (ObjectSlot).
 */
LAYOUT_CONSTANT slotsBinding = 7;

/**
 * The word of each of the scene's own leaves: its material, or
 * `placedLeaf` with its placement's index where its pattern is read in
 * its own space.
 */
LAYOUT_CONSTANT sceneLeavesBinding = 8;

/**
 * The word of each tile leaf, by its index less 0x80000000, as a scene
 * leaf's.
 */
LAYOUT_CONSTANT tileLeavesBinding = 9;

/**
 * The asks: a header of eight words (count, dropped, stand-in pixels,
 * five spare), then two words an ask (the node with bit 31 set for a
 * sharp ray, the ray's t as float bits).
 */
LAYOUT_CONSTANT asksBinding = 10;

/**
 * One bit a node, set where a ray of the frame asked for it.
 */
LAYOUT_CONSTANT askedBinding = 11;

/**
 * The nodes again, as bytes, for the stamp a ray writes into a node it
 * enters.
 */
LAYOUT_CONSTANT nodeBytesBinding = 12;

/**
 * The frame block (`FrameBlock`).
 */
LAYOUT_CONSTANT frameBinding = 13;

/**
 * The tops grid's max pyramid, finest level first.
 */
LAYOUT_CONSTANT topsBinding = 14;

/**
 * Each object slot's last leaf, which a face no faced word paints
 * wears.
 */
LAYOUT_CONSTANT slotLastBinding = 15;

/**
 * The hits, rgba32f: t (negative for a miss), the normal (octahedral,
 * two snorm16), the material, and the cells walked in the steps view,
 * else how far the leaf's surface may stray.
 */
LAYOUT_CONSTANT hitsBinding = 16;

/**
 * The visibility at each hit, rgba16f: the sun's (1 lit, 0 shadowed),
 * how open the sky is, the lamp traced plus `maxLamps` times the rays
 * traced, and how much of the lamp is seen; each a mean over the rays.
 */
LAYOUT_CONSTANT visibilityBinding = 17;

/**
 * The light a smooth glass brings at its hits, rgba16f: its mirror and
 * its refraction mixed by Fresnel; at a sharp metal's hits the light its
 * mirror ray brings.
 */
LAYOUT_CONSTANT specularBinding = 18;

/**
 * The shown image, rgba8: the levels the window blits and a headless
 * run reads back.
 */
LAYOUT_CONSTANT shownBinding = 19;

/**
 * The scene's materials (`MaterialRecord`).
 */
LAYOUT_CONSTANT materialsBinding = 20;

/**
 * The ramps' stops, one vec4 each: the linear colour, w unused.
 */
LAYOUT_CONSTANT stopsBinding = 21;

/**
 * The lit frame, rgba16f, the drawn frame's size: each pixel's linear
 * colour and in alpha its hit's distance (negative for a miss), which
 * the light pass writes for the upscale pass.
 */
LAYOUT_CONSTANT litBinding = 22;

/**
 * Last frame's upscaled frame, rgba16f, the shown frame's size, read
 * through a bilinear sampler clamped at the edges: its linear colour
 * and in alpha its distance (`skyDistance` for a miss).
 */
LAYOUT_CONSTANT historyBinding = 23;

/**
 * This frame's upscaled frame, rgba16f, the shown frame's size, as
 * `historyBinding` holds it; the next frame reads it there.
 */
LAYOUT_CONSTANT historyOutBinding = 24;

/**
 * The scene's sky without its sun's disc, one vec4 each (w unused):
 * first `skyShapeCount` coefficients of the light it sheds on a
 * surface, then the share of the sun's power that reaches the scene
 * through the sky, per channel, then from `skyMapStart` the map of the
 * sky seen, `skyWidth` by `skyHeight`, row by row.
 */
LAYOUT_CONSTANT skyBinding = 25;

/**
 * The placements (`PlacementRecord`): first room for the tile
 * leaves whose pattern is read in their own space, then one a scene
 * leaf.
 */
LAYOUT_CONSTANT placementsBinding = 26;

/**
 * The placement of each hit, r32ui: the index of the placement its
 * pattern is read through, or `noPlacement` for the world.
 */
LAYOUT_CONSTANT placedBinding = 27;

/**
 * Last frame's shades, rgba16f, the drawn frame's width by `shadeLayers`
 * times its height: layer 0 the sun's visibility, how open the sky is,
 * the hit's distance (negative for a miss) and how many frames saw it, layer 1 + k / 4 lamp
 * k's share in channel k % 4; each a running mean of the frames the
 * hit was seen in. Only with upscaling (a pixel without).
 */
LAYOUT_CONSTANT shadesBinding = 28;

/**
 * This frame's shades, as `shadesBinding` holds them; the next frame
 * reads them there.
 */
LAYOUT_CONSTANT shadesOutBinding = 29;

/**
 * How many layers the shades have.
 */
LAYOUT_CONSTANT shadeLayers = 5;

/**
 * This frame's shades smoothed by the denoise passes, as
 * `shadesBinding` holds them but for layer 0's last channel, the
 * deviation the smoothing allows: the even rounds write it, and the
 * light pass reads it after the last.
 */
LAYOUT_CONSTANT smoothedBinding = 30;

/**
 * The shades the odd denoise rounds write and the next round reads.
 */
LAYOUT_CONSTANT smoothedOtherBinding = 31;

/**
 * How many rounds of the denoise pass run, each over twice the last's
 * stride; odd, so the last writes `smoothedBinding`.
 */
LAYOUT_CONSTANT denoiseRounds = 3;

/**
 * Where a denoise pass's round stands in the camera's flags, 2 bits.
 */
LAYOUT_CONSTANT denoiseShift = 8;

/**
 * How many bindings a pass of a scene frame has.
 */
LAYOUT_CONSTANT passBindingCount = 32;

/**
 * How many coefficients describe the light the sky sheds on a surface:
 * the nine real spherical harmonics up to the second band, in the order
 * (0,0), (1,-1), (1,0), (1,1), (2,-2), (2,-1), (2,0), (2,1), (2,2), of
 * the sky's irradiance over pi, so that their sum at a unit normal is
 * the radiance a white diffuse surface facing it sends.
 */
LAYOUT_CONSTANT skyShapeCount = 9;

/**
 * Where the sky map starts in the sky's vec4s: after the coefficients
 * and the sun's share.
 */
LAYOUT_CONSTANT skyMapStart = 10;

/**
 * The sky map's columns: equal steps of the bearing, atan2(y, x), from
 * -pi.
 */
LAYOUT_CONSTANT skyWidth = 128;

/**
 * The sky map's rows, from straight down to straight up: equal steps of
 * s from -1 to 1, where a direction's height z is s times |s|, so the
 * rows crowd about the horizon.
 */
LAYOUT_CONSTANT skyHeight = 64;

/**
 * The shaded view: each hit lit by the sun and the sky.
 */
LAYOUT_CONSTANT shadedView = 0;

/**
 * The view that colours each pixel by the cells its camera ray walked.
 */
LAYOUT_CONSTANT stepsView = 1;

/**
 * The view that colours each hit by its normal.
 */
LAYOUT_CONSTANT normalsView = 2;

/**
 * The camera's flag: the shadow pass ran, so the visibility image holds
 * the sun's visibility and the sky's openness (else every hit counts as
 * lit and open).
 */
LAYOUT_CONSTANT shadowsFlag = 1;

/**
 * The camera's flag: the specular pass ran, so a smooth glass shows the
 * specular image and a sharp metal mirrors it.
 */
LAYOUT_CONSTANT specularFlag = 2;

/**
 * The camera's flag: the frame is upscaled, so the light pass writes
 * the lit frame for the upscale pass, not the shown image, and the
 * shadow and shades passes read last frame's shades.
 */
LAYOUT_CONSTANT litFlag = 16;

/**
 * The camera's flag: the upscale pass has no last frame to read (the
 * first frame, a cut, a reload, a new size).
 */
LAYOUT_CONSTANT historyResetFlag = 32;

/**
 * The camera's flag: the camera stopped lately, so the upscale pass
 * lets a still pixel's own sample replace its history.
 */
LAYOUT_CONSTANT settleFlag = 64;

/**
 * How many frames the upscaler's jitter takes to land a drawn pixel's
 * sample once on each of its 2 by 2 shown pixels.
 */
LAYOUT_CONSTANT jitterPhases = 4;

/**
 * How many lamps the frame block holds at most, besides the sun.
 */
LAYOUT_CONSTANT maxLamps = 16;

/**
 * A lamp record's kind for a point (`LightKind::Point`).
 */
LAYOUT_CONSTANT pointLamp = 0;

/**
 * A lamp record's kind for parallel light (`LightKind::Directional`),
 * which a sun or a moon past the first sun also becomes.
 */
LAYOUT_CONSTANT directionalLamp = 1;

/**
 * A lamp record's kind for a glowing ball (`LightKind::Sphere`).
 */
LAYOUT_CONSTANT sphereLamp = 2;

/**
 * A lamp record's kind for a glowing parallelogram (`LightKind::Quad`).
 */
LAYOUT_CONSTANT quadLamp = 3;

/**
 * The material of a hit met past a stand-in, a node not built yet: it
 * may lie inside what the node holds, so its shades are kept as no
 * history.
 */
LAYOUT_CONSTANT standInMaterial = 0xFFFFFFFFu;

/**
 * The material of a miss that passed a node not built yet.
 */
LAYOUT_CONSTANT passedMaterial = 0xFFFFFFFEu;

/**
 * The bit of a leaf's word that marks the rest as its placement's
 * index, which holds its material.
 */
LAYOUT_CONSTANT placedLeaf = 0x80000000u;

/**
 * A hit's placement where its pattern is read in the world.
 */
LAYOUT_CONSTANT noPlacement = 0xFFFFFFFFu;

/**
 * A material record's `pattern` for a flat colour.
 */
LAYOUT_CONSTANT noPattern = 0xFFFFFFFFu;

/**
 * A material record's `kind` for a plastic (`MaterialKind::Plastic`).
 */
LAYOUT_CONSTANT plasticKind = 1;

/**
 * A material record's `kind` for a metal (`MaterialKind::Metal`).
 */
LAYOUT_CONSTANT metalKind = 2;

/**
 * A material record's `kind` for a glass (`MaterialKind::Glass`).
 */
LAYOUT_CONSTANT glassKind = 3;

/**
 * The camera of a scene frame's passes, as push constants, with last
 * frame's camera and the shown frame's size for the upscale pass.
 *
 * `forward` is the view's direction, `right` and `up` the film's half
 * width and half height one unit along it (scaled by tan(fov / 2) and
 * the aspect); `eye` is the eye in the world. A jittered camera's
 * `forward` leans by the jitter, and `right.w` and `up.w` hold the
 * jitter in its pixels (x right, y down).
 */
struct CameraBlock {
	/**
	 * The eye, w unused.
	 */
	LAYOUT_FLOAT4 eye;
	/**
	 * The view's direction, leaning by the jitter; w unused.
	 */
	LAYOUT_FLOAT4 forward;
	/**
	 * The film's half width one unit along the view; w the jitter's x
	 * in pixels.
	 */
	LAYOUT_FLOAT4 right;
	/**
	 * The film's half height one unit along the view; w the jitter's y
	 * in pixels.
	 */
	LAYOUT_FLOAT4 up;
	/**
	 * The drawn frame's width in pixels.
	 */
	LAYOUT_UINT width;
	/**
	 * The drawn frame's height in pixels.
	 */
	LAYOUT_UINT height;
	/**
	 * The view shown: `shadedView`, `stepsView` or `normalsView`.
	 */
	LAYOUT_UINT view;
	/**
	 * `shadowsFlag`, `specularFlag`, `litFlag`, `historyResetFlag` and
	 * `settleFlag`, and a denoise pass's round from `denoiseShift`.
	 */
	LAYOUT_UINT flags;
	/**
	 * Last frame's eye, w unused.
	 */
	LAYOUT_FLOAT4 lastEye;
	/**
	 * Last frame's `forward`.
	 */
	LAYOUT_FLOAT4 lastForward;
	/**
	 * Last frame's `right`.
	 */
	LAYOUT_FLOAT4 lastRight;
	/**
	 * Last frame's `up`.
	 */
	LAYOUT_FLOAT4 lastUp;
	/**
	 * The shown frame's width in pixels.
	 */
	LAYOUT_UINT shownWidth;
	/**
	 * The shown frame's height in pixels.
	 */
	LAYOUT_UINT shownHeight;
	/**
	 * Last frame's drawn width in pixels.
	 */
	LAYOUT_UINT lastWidth;
	/**
	 * Last frame's drawn height in pixels.
	 */
	LAYOUT_UINT lastHeight;
};

/**
 * A lamp as the passes read it, the scene's `Light` with its power as
 * the renderer reads it: a point's or a sphere's power over the squared
 * distance, a quad's over its area its radiance, a directional light's
 * what a surface facing it receives.
 */
struct LampRecord {
	/**
	 * A point, a sphere's centre or a quad's corner, in the world; w a
	 * sphere's radius.
	 */
	LAYOUT_FLOAT4 at;
	/**
	 * A quad's first edge, or the unit direction toward a directional
	 * light; w unused.
	 */
	LAYOUT_FLOAT4 along;
	/**
	 * A quad's second edge, lit on the side their cross product faces;
	 * w unused.
	 */
	LAYOUT_FLOAT4 across;
	/**
	 * The power, per channel; w the kind (`pointLamp`, ...) as a float.
	 */
	LAYOUT_FLOAT4 power;
};

/**
 * The frame block the passes read, written between frames.
 */
struct FrameBlock {
	/**
	 * The eye's integer place on the grid of 2^30 a side over the
	 * region, clamped to [1 - 2^30, 2^31 - 1]; w the frame's stamp byte.
	 */
	LAYOUT_INT4 eyePlace;
	/**
	 * The eye from its integer place, in places: within it, or beyond
	 * it for an eye clamped far out; w one place's length.
	 */
	LAYOUT_FLOAT4 eyeFraction;
	/**
	 * The root's kind and payload, how many nodes and run words the
	 * arrays hold room for.
	 */
	LAYOUT_UINT4 root;
	/**
	 * How many surfaces, solids, lists and references the arrays hold
	 * room for.
	 */
	LAYOUT_UINT4 limits;
	/**
	 * How many cuts and slots the arrays hold room for, how many scene
	 * leaves and tile leaves the buffers hold.
	 */
	LAYOUT_UINT4 more;
	/**
	 * The asks' capacity, the cap on the cells a ray walks, z unused,
	 * and how many materials the scene has.
	 */
	LAYOUT_UINT4 flags;
	/**
	 * The unit direction toward the sun; w its disc's half angle.
	 */
	LAYOUT_FLOAT4 sun;
	/**
	 * The sun's power, what a surface facing it receives; w the radiance
	 * its disc sends per unit of power, 0 where it shows no disc.
	 */
	LAYOUT_FLOAT4 sunPower;
	/**
	 * The tops grid's corner from the eye (x, y), a column's side and
	 * the eye's height.
	 */
	LAYOUT_FLOAT4 topsFrame;
	/**
	 * The tops grid's columns a side (0 for no grid) and levels.
	 */
	LAYOUT_UINT4 topsSize;
	/**
	 * The scene's grade: its exposure, 1 for the filmic curve (0 for
	 * clamped), z and w unused.
	 */
	LAYOUT_FLOAT4 grade;
	/**
	 * How many lamps `lamps` holds; y the frame the shadow pass draws
	 * its samples by (`FrameInput::frame`); z how many frames the camera
	 * stood still (`FrameInput::still`); w how many rays of each kind the
	 * shadow pass traces from a drawn pixel (`FrameInput::shadowRays`).
	 */
	LAYOUT_UINT4 lighting;
	/**
	 * The scene's lights but the sun, unshadowed, the first `maxLamps`.
	 */
#ifdef __cplusplus
	std::array<LampRecord, maxLamps> lamps;
#endif
#ifndef __cplusplus
	LampRecord lamps[maxLamps];
#endif
};

/**
 * A material as the passes read it.
 */
struct MaterialRecord {
	/**
	 * The flat colour (a ramp's middle stop), linear; w the roughness,
	 * 0 to 1.
	 */
	LAYOUT_FLOAT4 albedo;
	/**
	 * What a glass absorbs per metre, per channel; w its index of
	 * refraction.
	 */
	LAYOUT_FLOAT4 absorb;
	/**
	 * The light it gives off, its glow times its strength, linear; w
	 * unused.
	 */
	LAYOUT_FLOAT4 glow;
	/**
	 * The kind (`MaterialKind`).
	 */
	LAYOUT_UINT kind;
	/**
	 * The pattern the light pass runs for its colour, or `noPattern`.
	 */
	LAYOUT_UINT pattern;
	/**
	 * Its ramp's first stop.
	 */
	LAYOUT_UINT firstStop;
	/**
	 * How many stops its ramp has.
	 */
	LAYOUT_UINT stopCount;
};

/**
 * Where a leaf stands, as the light pass reads a pattern in its own
 * space (`Placement`): the point in its space is the rows' dot products
 * with the world point less the origin.
 */
struct PlacementRecord {
	/**
	 * The linear part's first row, world to the leaf's space; w the
	 * origin's x in the world.
	 */
	LAYOUT_FLOAT4 x;
	/**
	 * The second row; w the origin's y.
	 */
	LAYOUT_FLOAT4 y;
	/**
	 * The third row; w the origin's z.
	 */
	LAYOUT_FLOAT4 z;
	/**
	 * The leaf's material; y, z and w unused.
	 */
	LAYOUT_UINT4 material;
};

#ifdef __cplusplus
}
#endif
#undef LAYOUT_CONSTANT
#undef LAYOUT_UINT
#undef LAYOUT_FLOAT4
#undef LAYOUT_INT4
#undef LAYOUT_UINT4

#endif
