#pragma once

#include "shader/frame_layout.h"
#include "viewer/device.h"
#include "viewer/looks.h"
#include "viewer/memory.h"
#include "viewer/options.h"
#include "viewer/pipeline.h"
#include "viewer/timing.h"
#include "viewer/upload.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kodanuki::viewer {

/**
 * How many lanes a pass dispatches: one a drawn pixel or one a shown
 * pixel.
 */
enum class PassScale {
	/**
	 * One lane a drawn pixel.
	 */
	Full,
	/**
	 * One lane a shown pixel.
	 */
	Shown,
	/**
	 * One lane a drawn pixel, the width rounded up to whole rows of
	 * the workgroup's side times the lamps, so that each workgroup can
	 * take the pixels of one lamp (the shadow pass).
	 */
	Lamped,
};

/**
 * One pass of a scene frame: a compute shader run over the frame.
 *
 * Every pass has the same bindings (`source/shader/frame_layout.h`) and
 * reads the camera as push constants. The frame runs its passes in
 * order, each between two timestamps and followed by one barrier, so a
 * pass sees everything the passes before it wrote:
 *
 * - `march` (`march.comp`) walks one camera ray a pixel through the
 *   tree (`tree.glsl`) as a sharp ray, asking for each node it meets
 *   that is not built (or, being loose, not fine enough), and writes the
 *   hits and the placement each hit's pattern is read through (its
 *   leaf's, where the pattern is read in the leaf's own space). A pixel
 *   that showed a node not built yet counts as a stand-in, and a hit it
 *   met past one is a stand-in's (`standInMaterial`, drawn in its grey):
 *   it may lie inside what the node holds.
 * - `shadow` (`shadow.comp`) walks a ray from each camera hit toward
 *   a point of the sun's disc into the visibility image: 1 lit, 0
 *   shadowed (a surface
 *   facing away is shadowed; every hit lit without a
 *   sun of power). It starts two footprints (or twice the leaf's
 *   looseness) off the surface, walks as a sharp ray within 32
 *   footprints and a metre, and as a loose one beyond. From the same
 *   start it walks one loose occlusion ray, cosine-weighted about the
 *   normal, as far as 4% of the hit's distance but at most 2.5 metres,
 *   into the image's second channel: how open the sky is, the distance
 *   met over that reach, 1 where it meets nothing or where the reach
 *   is under 8 footprints (too short to show, on far hits). From the
 *   same start it walks a ray toward a point of one lamp (a point, of
 *   a sphere's disc facing the hit, of a quad), as far as that point:
 *   lamp (x + 3 y + frame) mod the lamps, so a 3 by 3 block holds each
 *   of up to 9, into the last two channels: the lamp plus 16 times the
 *   rays traced, and whether it is seen (a lamp's point behind the
 *   surface counts as unseen, as the sun's does, so that where two
 *   surfaces touch the one facing away does not lend the other its
 *   light through the shades' history). A ray that meets a node not
 *   built yet stops there, and its pixel counts as no ray traced (0
 *   rays), what lies there not known. Each ray's direction
 *   (the sun's within its disc, the occlusion's about the normal, a
 *   lamp's point) is one of 9 spread over the pixel's 3 by 3 block, all
 *   moved by one random offset a frame (`FrameBlock::lighting` y; fixed
 *   without upscaling), so the shades pass's 3 by 3 takes 9 spread
 *   samples a frame and its shades new ones each frame. A pixel traces
 *   `--shadow-rays` rays of each kind (`FrameBlock::lighting` w, 1 by
 *   default), each one of 9 times as many spread over the block, into
 *   their means; with upscaling a hit seen in fewer than 4 frames (last
 *   frame's shades at its point, found as the shades pass finds them)
 *   traces at least 4.
 *   Every ray goes through one walk and reads its hit afresh, so the
 *   shader holds the walk once and nothing of the hit rides the walk's
 *   registers, which keeps the pass at three waves a SIMD. Its lanes
 *   take the pixels so that a workgroup's all trace one lamp (8 rows of
 *   every lamps-th pixel of 8 times the lamps columns): a wave's lamp
 *   rays then go one way, and it walks them faster than rays toward
 *   several lamps, the slowest of which it would wait for.
 * - `specular` (`specular.comp`) traces, from each camera hit on a
 *   glass, the mirror ray and the refracted path (Snell's law in, walked
 *   inside the glass to where it leaves, back by total internal
 *   reflection, on through at most four more interfaces, absorbed along
 *   its length inside), each end shaded as the light pass shades a hit
 *   (by its flat colour; lit by its own ray toward the sun, the
 *   refracted path's end only as far as the faces it entered and left
 *   the glass by are parallel, a pane, and as the glass is lit
 *   otherwise, and by its own loose ray toward a point of each of the
 *   `pathLamps` lamps that light it most, each shown pixel the upscaler
 *   lands the drawn pixel's samples on taking the next point of its own
 *   evenly spread sequence (`pathSpot()`), glasses blocking, the
 *   others taken as seen, so the cost does not grow with the lamps; a
 *   ray toward the sun or a lamp that meets a node not built yet sees
 *   it, as a hit nothing is known of is lit) or
 *   the sky, the sun's disc or a lamp
 *   it meets,
 *   and mixes them by the Fresnel reflectance into the specular image;
 *   from each hit on a sharp metal (`isMirror()`), the mirror ray alone,
 *   without the sun's disc, which its gloss shows, and with the sphere
 *   and quad lamps it meets where the metal is smoother than 0.1
 *   (`mirrorsLamps()`), whose gloss then leaves them out; a rougher
 *   one's gloss spreads them.
 * - `shades` (`shades.comp`, with shadows and upscaling) writes each
 *   hit's shades (`shades.glsl`): the shadow pass's visibility,
 *   openness and lamps averaged over the 3 by 3 drawn pixels within 3%
 *   of its distance and facing within 37 degrees of its normal, each
 *   weighed by its rays, a lamp over those that traced it, else unknown;
 *   over the 5 by 5 while it was seen in fewer than 4 frames; then
 *   blended into last frame's shades at its point through last frame's
 *   camera (of the 2 by 2 drawn pixels nearest it, the nearest whose
 *   distance is within 3% of its), the mean of the frames that saw it,
 *   this frame taking 1 / (frames + 1) (frames up to 2048), and while
 *   the point moved a drawn pixel or more at least 5% (15% as it moved
 *   8), its frames then counted no further than that leaves room for.
 *   What is unknown (no ray traced it) leaves last frame's shades as
 *   they were and counts no frame; a point no frame saw is lit where
 *   nothing is known and its unknown lamps are unseen. A stand-in's hit
 *   keeps no shades, as a miss does (lit, open, no lamp seen), so what
 *   it saw from inside a solid does not stay with the surface built
 *   there.
 * - `denoise1` to `denoise3` (`denoise.comp`, with shades) smooth the
 *   shades, an a-trous round each (3 by 3 taps 1, 2 and 4 drawn pixels
 *   apart, weighed 1/4, 1/2, 1/4 each way): a tap weighs in by how near
 *   its point lies to the hit's plane (e^-1 at 1% of its distance), its
 *   normal's cosine to the 64th, and how far its shades (the most any
 *   one differs) stray within 4 deviations of the hit's (e^-1). The
 *   deviation is the binomial one of the mean of the hit's samples
 *   (9 times the rays a frame over up to 39 frames, a lamp's shared by
 *   the lamps), and each round carries it on as the deviation of its
 *   weighted mean.
 * - `light` (`light.comp`) shades each pixel into the shown image (or,
 *   with upscaling, its linear colour and distance into the lit frame): a
 *   hit's colour (flat, or its pattern's value through its ramp, the
 *   pattern compiled from the scene at load and read at the hit in its
 *   placement's space, as the renderer reads it) shaded by its material
 *   (`shading.glsl`) in the sun where it sees it, the lamps and the sky
 *   (each taken by its smoothed shades with upscaling, else by the
 *   shadow pass's visibility averaged as the shades pass averages it),
 *   a sharp metal mirroring its specular light; a glass its
 *   specular light, or without that pass the sky through a metre of it
 *   mixed with the mirrored sky by Fresnel; a miss the sky and the
 *   sun's disc (the horizon's colour where the ray passed a node not
 *   built yet); then the scene's grade (its exposure and curve) and the
 *   sRGB encoding. The steps and normals views are shown here too.
 * - `upscale` (`upscale.comp`, with upscaling) turns the lit frame, drawn
 *   at half the shown size each way by a jittered camera
 *   (`viewer/upscale.h`), into the shown size: a lane a shown pixel, 16
 *   by 16 a workgroup, whose 12 by 12 drawn pixels around it are loaded
 *   once, tonemapped (Karis) and in YCoCg, into shared memory. It finds
 *   last frame's upscaled frame where the pixel's point (the distance
 *   of the drawn sample nearest it, along its ray) was, through last
 *   frame's camera, and reads it there by Catmull-Rom; it drops it where
 *   no distance there is within 3% of one of the nearest 2 by 2 drawn
 *   samples' (a disocclusion, filled by this frame upsampled by
 *   Catmull-Rom) and clips it toward the middle of the 3 by 3's colour
 *   box, its mean give or take a few deviations (fewer as it moves, and
 *   within the nearest 2 by 2's colours; once n below is 16 or more the
 *   history is kept whatever the depths and not clipped).
 *   This frame's samples weigh in by how near they land on the pixel,
 *   more as the history moved, and on a camera that stood still for
 *   n frames (`FrameBlock::lighting` z; counted again from 0 when a
 *   load lands or a frame meets a node not built yet) by 1 / (1 + n / 4) at most, the
 *   mean of the samples that landed, and the rest moves on by a share of the
 *   upsampled frame. It writes this frame's upscaled frame (rounded to
 *   half floats) for the next frame, and the shown image, through the
 *   scene's grade and dithered.
 */
struct Pass {
	/**
	 * Its name in the timings and the report.
	 */
	std::string name;
	/**
	 * Its pipelines, each with a descriptor set of its own, which the
	 * frames take in turn: one, or two for the upscale pass (the two
	 * history images trade places); none where it does not run.
	 */
	std::vector<ComputePipeline> pipelines;
	/**
	 * How many lanes it dispatches.
	 */
	PassScale scale;
	/**
	 * The lanes a side of its workgroups, the shader's local size.
	 */
	std::uint32_t side;
	/**
	 * The flags it adds to the camera's (`litFlag` for the shadow,
	 * shades, denoise and light passes with upscaling; a denoise pass's
	 * round at `denoiseShift`).
	 */
	std::uint32_t flags;
	/**
	 * Whether it runs, as the viewer's options say.
	 */
	bool runs;
};

/**
 * The images the passes of a scene frame share, and the sampler the
 * history is read through. An image a frame does not use (the lit
 * frame and the history without upscaling) is one pixel.
 */
struct FrameImages {
	/**
	 * The hits, rgba32f, the drawn size.
	 */
	StorageImage hits;
	/**
	 * The placement each hit's pattern is read through, r32ui, the
	 * drawn size.
	 */
	StorageImage placed;
	/**
	 * The sun's visibility at the hits, how open the sky is around
	 * them, the lamp each traced and whether it saw it, rgba16f, the
	 * drawn size.
	 */
	StorageImage visibility;
	/**
	 * The light glasses bring and sharp metals mirror, rgba16f, the drawn
	 * size.
	 */
	StorageImage specular;
	/**
	 * The lit frame, rgba16f, the drawn size: the upscale pass's input.
	 */
	StorageImage lit;
	/**
	 * The two upscaled frames, rgba16f, the shown size: the upscale
	 * pass's pipeline k writes image k and reads the other.
	 */
	std::array<StorageImage, 2> history;
	/**
	 * The two frames' shades (`shadesBinding`), rgba16f, the drawn
	 * width by `shadeLayers` times its height: pipeline k writes image
	 * k and reads the other.
	 */
	std::array<StorageImage, 2> shades;
	/**
	 * The shades the denoise passes smooth (`smoothedBinding` and
	 * `smoothedOtherBinding`), as large as the shades.
	 */
	std::array<StorageImage, 2> smoothed;
	/**
	 * The bilinear sampler the history is read through.
	 */
	VkSampler sampler;
	/**
	 * The shown image, rgba8 unorm, the shown size: what the window
	 * blits and a headless run reads back.
	 */
	StorageImage shown;
};

/**
 * The passes of a scene frame, in the order they run, and their images.
 */
struct ScenePasses {
	/**
	 * The images.
	 */
	FrameImages images;
	/**
	 * `march`, `shadow`, `specular`, `shades`, `denoise1` to `denoise3`,
	 * `light`, `upscale`.
	 */
	std::vector<Pass> passes;
	/**
	 * The size the frame is drawn at: the shown size, or half of it each
	 * way with upscaling.
	 */
	VkExtent2D drawnSize;
};

/**
 * What the passes of a scene frame are made from.
 */
struct PassSetup {
	/**
	 * The viewer's options: which passes run, and at which scale.
	 */
	const ViewerOptions& options;
	/**
	 * The shown frame's size in pixels.
	 */
	VkExtent2D size;
	/**
	 * The light pass's words, with the scene's patterns.
	 */
	std::span<const std::uint32_t> lightWords;
};

/**
 * The buffers the passes are bound to.
 */
struct PassBuffers {
	/**
	 * The tree's buffers.
	 */
	const TreeBuffers& tree;
	/**
	 * The looks' buffers.
	 */
	const LookBuffers& looks;
};

/**
 * One scene frame to record.
 */
struct PassFrame {
	/**
	 * The passes.
	 */
	const ScenePasses& passes;
	/**
	 * The tree's buffers.
	 */
	const TreeBuffers& buffers;
	/**
	 * The camera block every pass reads, each with its own flags added.
	 */
	CameraBlock camera;
	/**
	 * How many frames were recorded, this one included: which of a
	 * pass's pipelines runs.
	 */
	std::uint32_t drawn;
	/**
	 * How many lamps the frame lights by (`FrameBlock::lighting` x).
	 */
	std::uint32_t lamps;
};

/**
 * Return the passes of a scene frame and their images; the passes that
 * run have their pipelines, bound to the images (the upscale pass's two
 * each to one history image to write and the other to read). A GPU
 * whose push constants cannot hold the camera block (`CameraBlock`, 160
 * bytes; Vulkan promises 128) prints a message and exits 1.
 *
 * @param device The device.
 * @param setup The options, the shown frame's size and the light pass's
 * words.
 */
ScenePasses createdScenePasses(const Device& device, const PassSetup& setup);

/**
 * Destroy the passes and their images.
 *
 * @param device The device.
 * @param passes The passes.
 */
void destroyScenePasses(const Device& device, const ScenePasses& passes);

/**
 * Bind the passes that run to the buffers, after they changed; only
 * while no frame reads them.
 *
 * @param device The device.
 * @param passes The passes.
 * @param buffers The tree's and the looks' buffers.
 */
void bindPassBuffers(const Device& device, const ScenePasses& passes, const PassBuffers& buffers);

/**
 * Return the passes with their images made anew at a new size and
 * bound again; the old images are destroyed. Only while no submitted
 * frame reads them.
 *
 * @param device The device.
 * @param passes The passes.
 * @param setup The options and the new shown size; its light words go
 * unused.
 */
ScenePasses resizedPasses(const Device& device, const ScenePasses& passes, const PassSetup& setup);

/**
 * Return the passes with the light pass made anew from new words (the
 * old one destroyed) and bound to the images; its buffers are bound by
 * `bindPassBuffers()` after. Only while no frame reads them.
 *
 * @param device The device.
 * @param passes The passes.
 * @param words The light pass's new words.
 */
ScenePasses withLightWords(const Device& device, const ScenePasses& passes, std::span<const std::uint32_t> words);

/**
 * Return the names of the passes that run, in order: the timings' and
 * the report's passes.
 *
 * @param passes The passes.
 */
std::vector<std::string> runningPassNames(const ScenePasses& passes);

/**
 * Return the camera's flags for a frame: which passes ran.
 *
 * @param options The viewer's options.
 */
std::uint32_t frameFlags(const ViewerOptions& options);

/**
 * Record a scene frame: the asked bits cleared, each pass that runs
 * (its pipeline of the frame's turn, the camera with its flags) between
 * its two timestamps and followed by a barrier, and a barrier before the
 * host reads the asks and the shown image.
 *
 * @param commands The command buffer.
 * @param frame The passes, the buffers and the camera.
 * @param timing Timestamps for the passes of `runningPassNames()`.
 */
void recordPasses(VkCommandBuffer commands, const PassFrame& frame, const Timing& timing);

}
