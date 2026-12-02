/**
 * The layout of a scene frame on the GPU, shared by the GLSL of its
 * passes and the C++ that fills and binds it (`viewer/passes.cpp`,
 * `viewer/upload.cpp`, `viewer/upscale.cpp`, `viewer/looks.cpp`): the
 * binding numbers, the camera's push constants (with last frame's
 * camera for the upscale pass), the frame block and a material's
 * record, each written once.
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
 * The material of each of the scene's own leaves.
 */
LAYOUT_CONSTANT sceneLeavesBinding = 8;

/**
 * The material of each tile leaf, by its index less 0x80000000.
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
 * The sun's visibility at each hit, r16f: 1 lit, 0 shadowed.
 */
LAYOUT_CONSTANT visibilityBinding = 17;

/**
 * The light a smooth glass brings at its hits, rgba16f: its mirror and
 * its refraction mixed by Fresnel.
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
 * How many bindings a pass of a scene frame has.
 */
LAYOUT_CONSTANT passBindingCount = 25;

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
 * the sun's visibility (else every hit counts as lit).
 */
LAYOUT_CONSTANT shadowsFlag = 1;

/**
 * The camera's flag: the specular pass ran, so a smooth glass shows the
 * specular image.
 */
LAYOUT_CONSTANT specularFlag = 2;

/**
 * The camera's flag: the shadow and specular passes trace one pixel of
 * each 2 by 2 block, the block's turn, and the block takes it.
 */
LAYOUT_CONSTANT halfFlag = 4;

/**
 * Where the block's turn (0 to 3, x the low bit, y the high) starts in
 * the camera's flags.
 */
LAYOUT_CONSTANT turnShift = 8;

/**
 * The camera's flag: the light pass writes the lit frame for the
 * upscale pass, not the shown image.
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
 * The material of a hit on a stand-in, a node not built yet.
 */
LAYOUT_CONSTANT standInMaterial = 0xFFFFFFFFu;

/**
 * The material of a miss that passed a node not built yet.
 */
LAYOUT_CONSTANT passedMaterial = 0xFFFFFFFEu;

/**
 * A material record's `pattern` for a flat colour.
 */
LAYOUT_CONSTANT noPattern = 0xFFFFFFFFu;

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
	 * `shadowsFlag`, `specularFlag`, `halfFlag`, `litFlag`,
	 * `historyResetFlag`, `settleFlag` and the block's turn at
	 * `turnShift`.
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
	 * The asks' capacity, the cap on the cells a ray walks, the
	 * stand-in mode (0) and how many materials the scene has.
	 */
	LAYOUT_UINT4 flags;
	/**
	 * The unit direction toward the sun; w its half angle.
	 */
	LAYOUT_FLOAT4 sun;
	/**
	 * The sun's power, w unused.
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
};

/**
 * A material as the passes read it.
 */
struct MaterialRecord {
	/**
	 * The flat colour (a ramp's middle stop), linear; w unused.
	 */
	LAYOUT_FLOAT4 albedo;
	/**
	 * What a glass absorbs per metre, per channel; w its index of
	 * refraction.
	 */
	LAYOUT_FLOAT4 absorb;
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

#ifdef __cplusplus
}
#endif
#undef LAYOUT_CONSTANT
#undef LAYOUT_UINT
#undef LAYOUT_FLOAT4
#undef LAYOUT_INT4
#undef LAYOUT_UINT4

#endif
