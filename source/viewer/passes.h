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
 * How many lanes a pass dispatches: one a drawn pixel, one a 2 by 2
 * block of them, or one a shown pixel.
 */
enum class PassScale {
	/**
	 * One lane a drawn pixel.
	 */
	Full,
	/**
	 * One lane a 2 by 2 block of drawn pixels.
	 */
	Half,
	/**
	 * One lane a shown pixel.
	 */
	Shown,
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
 *   hits. A pixel that showed a node not built yet counts as a stand-in.
 * - `shadow` (`shadow.comp`) walks a ray from each camera hit toward
 *   the sun into the visibility image: 1 lit, 0 shadowed (a surface
 *   facing away is shadowed, a stand-in lit). It starts two footprints
 *   (or twice the leaf's looseness) off the surface, walks as a sharp
 *   ray within 32 footprints and a metre, and as a loose one beyond. At
 *   half rate it traces the block's turn and the block takes it.
 * - `specular` (`specular.comp`) traces, from each camera hit on a
 *   glass, the mirror ray and the refracted path (Snell's law in, walked
 *   inside the glass to where it leaves, back by total internal
 *   reflection, on through at most four more interfaces, absorbed along
 *   its length inside), each end lit by the sun and the sky or the sky
 *   itself, and mixes them by the Fresnel reflectance into the specular
 *   image. At half rate a block's first glass pixel from its turn on is
 *   traced and its glass pixels take it.
 * - `light` (`light.comp`) shades each pixel into the shown image (or,
 *   with upscaling, its linear colour and distance into the lit frame): a
 *   hit's colour (flat, or its pattern's value through its ramp, the
 *   pattern compiled from the scene at load) lit by the sun where it
 *   sees it (Lambert) and by the sky and the ground around; a glass its
 *   specular light, or without that pass the sky through a metre of it
 *   mixed with the mirrored sky by Fresnel; a miss the sky (the
 *   horizon's colour where the ray passed a node not built yet); hits
 *   fade into the horizon's colour over 30 km; then a Hable filmic curve
 *   and the sRGB encoding. The steps and normals views are shown here
 *   too.
 * - `upscale` (`upscale.comp`, with upscaling) turns the lit frame, drawn
 *   at half the shown size each way by a jittered camera
 *   (`viewer/upscale.h`), into the shown size: a lane a shown pixel, 16
 *   by 16 a workgroup, whose 12 by 12 drawn pixels around it are loaded
 *   once, tonemapped (Karis) and in YCoCg, into shared memory. It finds
 *   last frame's upscaled frame where the pixel's point (the nearest of
 *   the 3 by 3 drawn samples around it, along its ray) was, through last
 *   frame's camera, and reads it there by Catmull-Rom; it drops it where
 *   its distance does not match (a disocclusion, filled by this frame
 *   upsampled by Catmull-Rom) and clamps it to the 3 by 3's colour box
 *   (wide while still, tight within the nearest 2 by 2 as it moves).
 *   This frame's samples weigh in by how near they land on the pixel,
 *   more as the history moved, and the rest moves on by a share of the
 *   upsampled frame. It writes this frame's upscaled frame (rounded to
 *   half floats) for the next frame, and the shown image, through the
 *   filmic curve and dithered.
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
	 * The flags it adds to the camera's (`litFlag` for the light pass
	 * with upscaling).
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
	 * The sun's visibility at the hits, r16f, the drawn size.
	 */
	StorageImage visibility;
	/**
	 * The light glasses bring, rgba16f, the drawn size.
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
	 * `march`, `shadow`, `specular`, `light`, `upscale`.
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
 * Return the camera's flags for a frame: which passes ran, whether the
 * shadow and specular passes run at half rate, and the 2 by 2 blocks'
 * turn, which steps on with each frame recorded.
 *
 * @param options The viewer's options.
 * @param drawn How many frames were recorded before, this one included.
 */
std::uint32_t frameFlags(const ViewerOptions& options, std::uint32_t drawn);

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
