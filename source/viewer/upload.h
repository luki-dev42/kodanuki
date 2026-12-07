#pragma once

#include "plugins/geometry/tree/tree.h"
#include "sdf/scene.h"
#include "shader/frame_layout.h"
#include "viewer/builders.h"
#include "viewer/device.h"
#include "viewer/leaves.h"
#include "viewer/memory.h"
#include "viewer/options.h"
#include "viewer/tops.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace kodanuki::viewer {

/**
 * One of the tree's arrays as a storage buffer over the very pages it
 * lies in: the GPU reads what the builders place there as they place
 * it. The array is reserved once and never moves, and its pages are
 * kept (`Choices::keepPages`), so the buffer stays valid while the tree
 * lives.
 */
struct ImportedArray {
	/**
	 * The buffer, from the page that holds the array's first byte to the
	 * one that holds its last reserved byte.
	 */
	VkBuffer buffer;
	/**
	 * The host memory it is bound to.
	 */
	VkDeviceMemory memory;
	/**
	 * Where the array starts in the buffer, in bytes.
	 */
	VkDeviceSize offset;
	/**
	 * The array's reserved bytes.
	 */
	VkDeviceSize range;
};

/**
 * The tree's arrays as the GPU reads them, one per binding of
 * `source/shader/frame_layout.h`.
 */
struct TreeArrays {
	/**
	 * The packed nodes.
	 */
	ImportedArray nodes;
	/**
	 * The surface leaves.
	 */
	ImportedArray surfaces;
	/**
	 * The solid leaves.
	 */
	ImportedArray solids;
	/**
	 * The face runs.
	 */
	ImportedArray runs;
	/**
	 * The program lists.
	 */
	ImportedArray lists;
	/**
	 * The program references.
	 */
	ImportedArray references;
	/**
	 * The program cuts.
	 */
	ImportedArray cuts;
	/**
	 * The object slots.
	 */
	ImportedArray slots;
};

/**
 * Everything of the tree the GPU reads and writes besides its passes'
 * images: the arrays where they lie, and host buffers for the leaves'
 * words and placements, the slots' last leaves, the tops, the asks and
 * the frame block, all kept mapped.
 */
struct TreeBuffers {
	/**
	 * The tree's arrays.
	 */
	TreeArrays arrays;
	/**
	 * The word of each of the scene's own leaves.
	 */
	Buffer sceneLeaves;
	/**
	 * The word of each tile leaf.
	 */
	Buffer tileLeaves;
	/**
	 * The tile leaves' placements, then the scene leaves'.
	 */
	Buffer placements;
	/**
	 * Each object slot's last leaf.
	 */
	Buffer slotLast;
	/**
	 * The tops' pyramid.
	 */
	Buffer tops;
	/**
	 * The asks a frame writes.
	 */
	Buffer asks;
	/**
	 * One bit a node asked for in the frame, cleared before each frame
	 * on the GPU.
	 */
	Buffer asked;
	/**
	 * The frame block.
	 */
	Buffer frame;
	/**
	 * How many scene leaves `sceneLeaves` holds.
	 */
	std::size_t sceneLeafCount;
	/**
	 * How many tile leaves `tileLeaves` has room for.
	 */
	std::size_t tileCapacity;
	/**
	 * How many slots `slotLast` has room for.
	 */
	std::size_t slotCapacity;
};

/**
 * Where the tree stood when the maintenance last left it: what the
 * frame block takes of it, read between frames.
 */
struct TreePlace {
	/**
	 * The region.
	 */
	Region region;
	/**
	 * The root's entry.
	 */
	CellEntry root;
	/**
	 * The frame's stamp byte.
	 */
	std::uint8_t frame;
};

/**
 * The sun the passes see: the scene's first sun or directional light,
 * else none (no power, no disc).
 */
struct SunLight {
	/**
	 * The direction toward it, as the scene gives it.
	 */
	std::array<float, 3> direction;
	/**
	 * Its power, per channel: what a surface facing it receives.
	 */
	std::array<float, 3> power;
	/**
	 * Its disc's half angle.
	 */
	float angle;
	/**
	 * The radiance its disc sends per unit of power, 1 / (pi sin^2 of
	 * the half angle); 0 for a directional light, a sun of no angle or
	 * none.
	 */
	float disc;
};

/**
 * What a frame block is written from.
 */
struct FrameInput {
	/**
	 * The tree's place.
	 */
	TreePlace place;
	/**
	 * The frame's camera.
	 */
	Camera camera;
	/**
	 * The sun.
	 */
	SunLight sun;
	/**
	 * The lamps but the sun (`lampsOf()`).
	 */
	const std::vector<LampRecord>& lamps;
	/**
	 * The scene's grade.
	 */
	Grade grade;
	/**
	 * The tops as uploaded last.
	 */
	const Tops& tops;
	/**
	 * How many materials the scene has.
	 */
	std::uint32_t materials;
	/**
	 * Which frame draws it, for the shadow pass's samples: 0 where the
	 * frame keeps no history (no upscaling), so they stay put.
	 */
	std::uint32_t frame;
	/**
	 * How many frames the camera stood still (`UpscaleHistory::still`).
	 */
	std::uint32_t still;
	/**
	 * How many rays of each kind the shadow pass traces from a drawn
	 * pixel (`ViewerOptions::shadowRays`).
	 */
	std::uint32_t shadowRays;
};

/**
 * What a frame shows: its view and the camera's flags
 * (`source/shader/frame_layout.h`).
 */
struct FrameShown {
	/**
	 * The view.
	 */
	FrameView view;
	/**
	 * The flags.
	 */
	std::uint32_t flags;
};

/**
 * Return the tree's buffers: its arrays mapped where they lie, the
 * scene leaves' words and placements written, the rest empty.
 *
 * A device that cannot map host memory prints a message and exits 1.
 *
 * @param device The device.
 * @param tree The tree.
 * @param scene The scene.
 * @param leaves The leaves.
 */
TreeBuffers createdTreeBuffers(const Device& device, const Tree& tree, const Scene& scene, const Leaves& leaves);

/**
 * Destroy the tree's buffers, once no frame reads them.
 *
 * @param device The device.
 * @param buffers The buffers.
 */
void destroyTreeBuffers(const Device& device, const TreeBuffers& buffers);

/**
 * Return the buffers with a new tree's arrays mapped in place of the
 * old one's, and the leaves' and slots' buffers cleared, once no frame
 * reads them; the old arrays' buffers are destroyed.
 *
 * @param device The device.
 * @param buffers The buffers.
 * @param tree The new tree.
 */
TreeBuffers remappedTree(const Device& device, const TreeBuffers& buffers, const Tree& tree);

/**
 * Return the buffers with the scene leaves' words and placements
 * written again, in larger buffers where they no longer fit (the tile
 * leaves' placements copied along); once no frame reads them, under
 * the tree's lock.
 *
 * @param device The device.
 * @param buffers The buffers.
 * @param scene The scene.
 * @param leaves The leaves.
 */
TreeBuffers withSceneLeaves(const Device& device, const TreeBuffers& buffers, const Scene& scene, const Leaves& leaves);

/**
 * Write a range of the tile leaves' words, and the placements they
 * name, into their buffers, which a frame may read meanwhile (a word
 * read is the old one or the new).
 *
 * @param buffers The buffers.
 * @param leaves The leaves.
 * @param range The tile leaves that changed.
 */
void writeTileWords(const TreeBuffers& buffers, const Leaves& leaves, const IndexRange& range);

/**
 * Write some slots' last leaves into their buffer, which a frame may
 * read meanwhile.
 *
 * @param buffers The buffers.
 * @param leaves The leaves.
 * @param range The slots that changed.
 */
void writeSlotLast(const TreeBuffers& buffers, const Leaves& leaves, const IndexRange& range);

/**
 * Write the tops' pyramid into its buffer, between frames.
 *
 * @param buffers The buffers.
 * @param tops The tops.
 */
void writeTops(const TreeBuffers& buffers, const Tops& tops);

/**
 * Write the frame block, between frames.
 *
 * @param buffers The buffers.
 * @param tree The tree, whose arrays' room it names.
 * @param input The tree's place, the camera, the sun and the tops.
 */
void writeFrameBlock(const TreeBuffers& buffers, const Tree& tree, const FrameInput& input);

/**
 * Return the asks the last frame wrote, nearest first; those met nearer
 * than `near` metres are counted as near.
 *
 * @param buffers The buffers.
 * @param near How near an ask goes ahead of every older one.
 */
AskedNodes readAsks(const TreeBuffers& buffers, double near);

/**
 * Clear the asks' header for the next frame.
 *
 * @param buffers The buffers.
 */
void clearAsks(const TreeBuffers& buffers);

/**
 * Return the camera block of a camera for a frame size and what the
 * frame shows: not jittered, the shown frame the drawn one, no last
 * frame.
 *
 * @param camera The camera.
 * @param size The frame's size in pixels.
 * @param shown The view and the camera's flags.
 */
CameraBlock cameraBlock(const Camera& camera, VkExtent2D size, const FrameShown& shown);

/**
 * Return the sun of a scene's lighting: its first sun or directional
 * light, else none.
 *
 * @param lighting The lighting.
 */
SunLight sunOf(const Lighting& lighting);

/**
 * Return the lamps of a scene's lighting the passes light by besides
 * its sun (`sunOf()`), the first `maxLamps`: a later sun or moon as
 * parallel light.
 *
 * @param lighting The lighting.
 */
std::vector<LampRecord> lampsOf(const Lighting& lighting);

/**
 * Return where a tree stands.
 *
 * @param tree The tree.
 */
TreePlace treePlace(const Tree& tree);

}
