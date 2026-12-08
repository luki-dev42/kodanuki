#pragma once

#include "core/frame.h"
#include "core/geometry.h"
#include "core/history.h"
#include "core/options.h"
#include "core/plugin.h"
#include "core/step.h"
#include "sdf/scene.h"
#include "shared/image.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * The frame the Source plugins set up: its time, its camera and what
 * changed.
 */
struct FrameState {
	/**
	 * How many frames were delivered before it.
	 */
	int index;
	/**
	 * The time the scene is evaluated at, in seconds (Renderer.file).
	 */
	double time;
	/**
	 * The camera it is drawn through.
	 */
	Camera camera;
	/**
	 * What changed since the frame before: Lights, Looks or Shapes where
	 * the scene evaluated anew differs from the frame before's (sceneAt()),
	 * Cut where a clip cuts or starts again.
	 */
	Change change;
	/**
	 * Whether the sequence starts over with it: the first frame after the
	 * world was built.
	 */
	bool restarted;
};

/**
 * What the frames of one loaded scene are drawn from, built when the
 * scene loads and kept until it loads again.
 */
struct World {
	/**
	 * What rays meet, as the Geometry plugin built it.
	 */
	Geometry geometry;
};

/**
 * What the last frame drew.
 */
struct Drawn {
	/**
	 * The image shown: each pixel's estimate's mean plus what the
	 * preparations brought it.
	 */
	Image image;
	/**
	 * The mean samples a pixel's estimate holds: the frame's, and those
	 * of the frames before it since the camera or the scene last changed.
	 */
	double samples;
	/**
	 * How many rounds of the pixel pass the frame ran: none where it
	 * had nothing left to draw.
	 */
	int rounds;
};

/**
 * Everything a run keeps from its first frame to its last.
 */
struct Renderer {
	/**
	 * The scene evaluated at the frame's time (FrameState.time), with the
	 * command line's settings applied.
	 */
	SceneFile file;
	/**
	 * The options of the run.
	 */
	Options options;
	/**
	 * The Geometry plugin.
	 */
	Plugin geometry;
	/**
	 * The Transport plugin.
	 */
	Plugin transport;
	/**
	 * The Execution plugin, whose extendRays every pass's step calls.
	 */
	Plugin execution;
	/**
	 * The Source plugins, in order.
	 */
	std::vector<Plugin> sources;
	/**
	 * The Sink plugins, in order.
	 */
	std::vector<Plugin> sinks;
	/**
	 * The Observer plugins, in order.
	 */
	std::vector<Plugin> observers;
	/**
	 * The chosen plugins that prepare a frame, in order
	 * (orderedPreparations()).
	 */
	std::vector<Plugin> preparations;
	/**
	 * The Stopping plugin.
	 */
	Plugin stopping;
	/**
	 * The frame being drawn.
	 */
	FrameState frame;
	/**
	 * The world, empty before the first frame.
	 */
	std::optional<World> world;
	/**
	 * Where the run stands: the frame drawn last or being drawn.
	 */
	FrameStep step;
	/**
	 * What a frame leaves the next.
	 */
	History history;
	/**
	 * What the last frame drew.
	 */
	Drawn drawn;
	/**
	 * The frame being drawn: what its passes read and fill.
	 */
	FrameDrawing drawing;
	/**
	 * Who is told of the steps: the observed and tallied hooks of the
	 * Source, Sink and Observer plugins, set once they are open.
	 */
	Observing observing;
	/**
	 * The plugins' states.
	 */
	States states;
	/**
	 * The scene file's path: as the command line gives it for the run's
	 * own scene, empty where it gives none, and as its portal resolved
	 * it for a world beyond.
	 */
	std::string path;
	/**
	 * The world each portal of the scene (Looks::portals) leads to, as
	 * worldOf() counts the run's worlds.
	 */
	std::vector<std::uint32_t> leads;
	/**
	 * The worlds the run's portals lead to, one for each other scene
	 * file a portal names, however many portals name it: each a
	 * renderer of its own, with its file, world, preparations and
	 * states, that draws no frame. A walk that enters a portal goes on
	 * in the world it leads to. Only the run's own renderer holds any;
	 * theirs are empty.
	 */
	std::vector<Renderer> beyond;
};

/**
 * Draw a run: open the renderer, then frames until a Source plugin
 * says none follows, each set up by the Source plugins and handed to
 * the Sink plugins, while the Observer plugins are told of the steps.
 *
 * @param file The scene, the command line's settings applied.
 * @param options The options read from the command line.
 */
int render(SceneFile file, const Options& options);

/**
 * Return the renderer of a run before it opens: the chosen plugins,
 * no frame drawn yet.
 *
 * Every other scene file a portal of the scene names, or of a scene so
 * named, is loaded as a world beyond (Renderer.beyond), once each. A
 * world beyond chooses the run's plugins but those whose preparation
 * reads the camera, as it has no lens of its own, and takes no Source,
 * Sink or Observer. The worlds share the tree's memory evenly
 * (Choices.worlds). A file that fails to load stops the run with its
 * error.
 *
 * @param file The scene, the command line's settings applied.
 * @param options The options read from the command line.
 */
Renderer rendererOf(SceneFile file, const Options& options);

/**
 * Return a world of a run: the run's own for 0, else one beyond a
 * portal (Renderer.beyond), counted from 1.
 *
 * @param renderer The run's renderer.
 * @param world The world.
 */
const Renderer& worldOf(const Renderer& renderer, std::uint32_t world);

/**
 * Renders one or multiple frames of a run with the given renderer.
 *
 * @param renderer The renderer holding all scene information.
 */
int runFrames(Renderer& renderer);

/**
 * Set the frame's time and take the scene at it: a file that read
 * `time` is evaluated again where the time differs from the frame's,
 * and what differs from the scene before (its lights, looks and
 * shapes) joins the frame's change; one that did not stays as it is. A scene whose
 * `render` or `clip` differs from the frame before's stops the run with
 * an error, as does an error of the file at that time. The core times
 * the evaluation as its step Evaluate.
 *
 * @param renderer The renderer.
 * @param time The time, in seconds.
 */
void sceneAt(Renderer& renderer, double time);

/**
 * Return a plugin's state, null where it keeps none.
 *
 * @param renderer The renderer.
 * @param name The plugin's name.
 */
void* stateOf(const Renderer& renderer, const std::string& name);

/**
 * Keep a plugin's state for the run.
 *
 * @param renderer The renderer.
 * @param name The plugin's name.
 * @param data The state.
 */
void keptState(Renderer& renderer, const std::string& name, std::shared_ptr<void> data);

} // namespace kodanuki
