#pragma once

#include "viewer/device.h"
#include "viewer/link.h"
#include "viewer/looks.h"
#include "viewer/maintenance.h"
#include "viewer/options.h"
#include "viewer/passes.h"
#include "viewer/timing.h"
#include "viewer/tops.h"
#include "viewer/upload.h"
#include "viewer/upscale.h"

#include <vulkan/vulkan.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace kodanuki::viewer {

/**
 * A scene drawn on the GPU: the link (the scene and its tree on the
 * CPU), the tree's and the looks' buffers, the frame's passes and the
 * tree's step between frames. The window and a headless run each drive
 * one.
 */
struct SceneView {
	/**
	 * The device it draws on.
	 */
	const Device& device;
	/**
	 * The scene and its tree.
	 */
	std::unique_ptr<Link> link;
	/**
	 * The tree's buffers; the builders' tile hook writes into them.
	 */
	TreeBuffers buffers;
	/**
	 * The scene's materials, stops and sky.
	 */
	LookBuffers looks;
	/**
	 * The patterns' GLSL the light pass was compiled with.
	 */
	std::string patterns;
	/**
	 * The frame's passes.
	 */
	ScenePasses passes;
	/**
	 * Their timestamps.
	 */
	Timing timing;
	/**
	 * The tops as last written into their buffer.
	 */
	Tops tops;
	/**
	 * What the main thread knows of the scene.
	 */
	SceneShown scene;
	/**
	 * The tree's work between frames.
	 */
	Maintenance maintenance;
	/**
	 * What the upscale pass keeps of the last frame.
	 */
	UpscaleHistory history;
	/**
	 * The shown frame's size in pixels.
	 */
	VkExtent2D size;
	/**
	 * The file's name without its folder and extension.
	 */
	std::string name;
	/**
	 * The viewer's options.
	 */
	ViewerOptions options;
	/**
	 * How many frames were recorded.
	 */
	std::uint32_t drawn;
};

/**
 * Return the scene of the viewer's options drawn on a device: the
 * scene loaded and its tree made (an error prints it and exits 1), its
 * looks written, the light pass compiled with its patterns (where glslc
 * fails, a message on stderr and the light pass without them,
 * `flatLightWords()`), the buffers and passes made, and the tree's tile
 * hook set.
 *
 * The shown frame takes the options' size, else the scene's render
 * size; with upscaling it is drawn at half that each way.
 *
 * @param device The device.
 * @param options The viewer's options.
 */
std::unique_ptr<SceneView> openedSceneView(const Device& device, const ViewerOptions& options);

/**
 * Draw the frame at a new size from now on: the frame's images made
 * anew, the upscale history reset and the view's pyramid widened or
 * narrowed for the builders; nothing for an empty or unchanged size.
 * Between frames.
 *
 * @param view The scene view.
 * @param size The new shown size in pixels.
 */
void resizeSceneView(SceneView& view, VkExtent2D size);

/**
 * Finish the maintenance, clear the tile hook, stop the builders and
 * destroy the GPU side, after the last frame.
 *
 * @param view The scene view.
 */
void closeSceneView(SceneView& view);

/**
 * Record a frame of the scene through a camera (jittered with
 * upscaling), count it, and keep its camera in the upscale history.
 *
 * @param commands The command buffer.
 * @param view The scene view.
 * @param camera The frame's camera, the one its tree step showed
 * (`shownCamera()`).
 * @param shown What the frame shows.
 */
void recordScene(VkCommandBuffer commands, SceneView& view, const Camera& camera, FrameView shown);

/**
 * Take the scene's new state after a maintenance: the scene as loaded
 * (its camera, clip and sun), its leaves' materials and its looks (the
 * light pass compiled again where the patterns changed; where glslc
 * fails the light pass keeps the last ones and the error shows), a tree
 * built anew mapped again, the tops written, the upscale history reset
 * where the file was loaded again; between frames.
 *
 * @param view The scene view.
 * @param result What the maintenance left.
 */
void takenScene(SceneView& view, const MaintenanceResult& result);

/**
 * Return the median of some values, 0 for none.
 *
 * @param values The values.
 */
double medianOf(std::vector<double> values);

/**
 * Return the milliseconds since a time.
 *
 * @param started The time.
 */
double millisecondsSince(std::chrono::steady_clock::time_point started);

/**
 * Return the sum of some values.
 *
 * @param values The values.
 */
double sumOf(const std::vector<double>& values);

/**
 * Print a summary of the tree's work: the maintenances' and the scene
 * loads' times, nodes built, held, tiles run.
 *
 * @param view The scene view.
 */
void printTreeSummary(const SceneView& view);

}
