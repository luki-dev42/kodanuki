#pragma once

#include "core/geometry.h"
#include "core/pixels.h"
#include "core/stopping.h"
#include "sdf/scene.h"
#include "shared/command_line.h"
#include "syntax/evaluator.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * How a `--use` key takes its value.
 */
enum class UseForm : std::uint8_t {
	/**
	 * Exactly one of the members.
	 */
	One,
	/**
	 * Any of the members joined by +, or none; they run in the key's
	 * order.
	 */
	Joined,
	/**
	 * Any of the members joined by +, or none; they run in the order
	 * given.
	 */
	Listed,
};

/**
 * The members and settings a run takes from the command line, which
 * every program that draws frames shares.
 */
struct Choices {
	/**
	 * The Geometry plugin's name, as `geometry/tree`.
	 */
	std::string geometry;
	/**
	 * The Transport plugin's name, as `transport/paths`.
	 */
	std::string transport;
	/**
	 * The Execution plugin's name, as `execution/packets`.
	 */
	std::string execution;
	/**
	 * The Stopping plugin's name, as `stopping/confidence_interval`.
	 */
	std::string stopping;
	/**
	 * The members of the points `geometry/tree` and `transport/paths`
	 * own (Detail, Build, Strategy, Sampler) that are on, by plugin
	 * name, as `sampler/sobol`, in their keys' order.
	 */
	std::vector<std::string> owned;
	/**
	 * How glass of roughness 0 answers, by its `--use smooth_glass=`
	 * name.
	 */
	std::string smoothGlass;
	/**
	 * Whether `geometry/tree` derives exact faces.
	 */
	bool faces;
	/**
	 * Whether a glow aim draws toward a ball round each glowing object
	 * instead of its cells, `--use glow_balls=`.
	 */
	bool glowBalls;
	/**
	 * Whether region holds a region given by hand.
	 */
	bool framed;
	/**
	 * The region the world is built over, where framed says so.
	 */
	Region region;
	/**
	 * The least cell size, 0 for the scene's.
	 */
	double least;
	/**
	 * The deepest the tree may grow, -1 for the region's own cap.
	 */
	int depth;
	/**
	 * How many megabytes the tree may hold before it forgets the cells
	 * no ray entered lately, 0 for a quarter of the machine's memory.
	 */
	double memory;
	/**
	 * How many threads: the workers of a pass, and the threads of the
	 * plugins' own work.
	 */
	int threads;
	/**
	 * Whether `geometry/tree` forgives a tile's error: a narrow tile step
	 * is printed and no tile runs, and a tile or bound error is printed
	 * once and leaves the tile empty, where the run otherwise exits 1.
	 * The renderer leaves it off; a program that must keep going after a
	 * broken edit sets it.
	 */
	bool forgiving;
	/**
	 * Whether `geometry/tree` keeps stale nodes: a built node that a
	 * changed object touches, or that the view asks finer, stays walkable
	 * and loose until it is built again, instead of being dropped, and the
	 * shapes it names are not given back while it stands. The renderer
	 * leaves it off; a program that draws while the tree grows sets it.
	 */
	bool keepStale;
	/**
	 * Whether `geometry/tree` keeps the memory pages of the spans its
	 * nodes free instead of handing them back to the system. The renderer
	 * leaves it off; a program that maps the tree's arrays where they lie
	 * sets it.
	 */
	bool keepPages;
	/**
	 * Whether `geometry/tree` writes the paint a reader that evaluates
	 * no program needs (Growth::paintWords): `build/faced_hits`'
	 * paint-only and split words and a filled leaf's side paints. The
	 * renderer leaves it off and reads the field; the GPU viewer sets it.
	 */
	bool paintWords;
	/**
	 * How many megabytes `geometry/tree` reserves for its arrays, 0 for a
	 * quarter of the machine's memory; at most 16 GiB either way.
	 */
	double reserve;
};

/**
 * One `--use` key: its name, the members it takes and what it chooses.
 * A key named after a point takes the names of its plugins there.
 */
struct UseKey {
	/**
	 * The name before the `=`.
	 */
	std::string name;
	/**
	 * How the key takes its value.
	 */
	UseForm form;
	/**
	 * The members it takes.
	 */
	std::vector<std::string> members;
	/**
	 * What the key chooses, in one line.
	 */
	std::string meaning;
};

/**
 * Load a scene file at a time, or print its error and exit 1 (rule 19).
 *
 * @param path The file.
 * @param time The number its `time` is bound to.
 */
SceneFile sceneAtOrExit(const std::string& path, double time);

/**
 * Load a scene file as a still, its `time` 0, or print its error and
 * exit 1 (rule 19).
 *
 * @param path The file.
 */
SceneFile sceneOrExit(const std::string& path);

/**
 * Return the choices of a run that names none: the default members,
 * exact faces, the scene's region, 8 threads and tile errors not
 * forgiven.
 */
Choices defaultChoices();

/**
 * Return the choices with one `--use name=value` applied.
 *
 * A value it does not know prints what the name takes and exits 1.
 *
 * @param choices The choices so far.
 * @param use The text after `--use`.
 */
Choices withUse(const Choices& choices, const std::string& use);

/**
 * Return every `--use` key with its members, which the parsing of
 * `--use` names when it refuses a value.
 */
std::vector<UseKey> useKeys();

/**
 * Read a command-line setting that overrides the scene's render
 * settings: --size, --seed, --tolerance, --margin, --samples, --batch,
 * --surfaces or --collisions.
 *
 * Where the flag at i is one, its values are read into the shot and i
 * moves to the last of them, and true comes back; otherwise false and
 * nothing changes.
 *
 * @param shot The shot the setting overrides.
 * @param argv The command line's words.
 * @param i The index of the flag.
 */
bool readSetting(Shot& shot, char** argv, int& i);

/**
 * Read a command-line choice of members and settings: --use, --region,
 * --least, --depth, --memory or --threads.
 *
 * Where the flag at i is one and its values are there, they are read
 * into the choices and i moves to the last of them, and true comes
 * back; otherwise false and nothing changes.
 *
 * @param choices The choices the flag changes.
 * @param arguments The command line.
 * @param i The index of the flag.
 */
bool readChoice(Choices& choices, const CommandLine& arguments, int& i);

/**
 * What a run draws with, read from the command line: the Source and
 * Sink plugins, the members and settings, and where the frames go.
 */
struct Options {
	/**
	 * The Source plugins, in the order they run.
	 */
	std::vector<std::string> sources;
	/**
	 * The Sink plugins, in the order they run.
	 */
	std::vector<std::string> sinks;
	/**
	 * The Observer plugins, in the order they are told of a step.
	 */
	std::vector<std::string> observers;
	/**
	 * The members and settings.
	 */
	Choices choices;
	/**
	 * --out: the image of a still, or the directory of a clip's frames.
	 */
	std::string out;
	/**
	 * --pfm: the linear image of a still, empty for none.
	 */
	std::string pfm;
	/**
	 * --time: the time a still of the file is drawn at, of a file with a
	 * clip or without; none where the file's clip plays.
	 */
	std::optional<double> time;
	/**
	 * The width frames are drawn at.
	 */
	int width;
	/**
	 * The height frames are drawn at.
	 */
	int height;
	/**
	 * The command line, which a reload applies again.
	 */
	CommandLine arguments;
};

/**
 * Return whether the plugin is on in the choices: the Geometry,
 * Execution and Stopping plugins and the owned members.
 *
 * @param choices The choices of the run.
 * @param name The plugin's name, as `sampler/sobol`.
 */
bool chosenIn(const Choices& choices, const std::string& name);

/**
 * Return whether a `--use` key switches the plugin at run time.
 *
 * @param name The plugin's name, as `execution/packets`.
 */
bool switchedByUse(const std::string& name);

/**
 * Return the plugins a run's options choose: the Source, Transport,
 * Geometry, Execution and Stopping plugins, the owned members, then the
 * Sink and Observer plugins.
 *
 * @param options The options of the run.
 */
std::vector<std::string> chosenPlugins(const Options& options);

/**
 * Read the command line into the scene's shot and the options: the
 * settings (readSetting), the choices (readChoice), `--use source=...`,
 * `--use sink=...` and `--use observer=...`, --out, --pfm and --time;
 * other flags are skipped.
 *
 * Without `--use source=`, the renderer draws the scene's frames, the
 * still or the frames of its clip (`source/scene`). Without
 * `--use sink=`, it writes a still to a file (`sink/file`) or a clip's
 * frames to a directory (`sink/frames`); a file with a clip is a still
 * where --time is given. Without `--use observer=`, it draws its
 * progress line (`observer/progress`); `observer=metrics+progress`
 * writes the metrics report too.
 *
 * A frame, of a still or of a clip, is drawn until its Stopping member
 * is done, at the render size. A wrong value prints what the flag takes
 * and exits 1.
 *
 * @param file The scene, whose shot the settings override.
 * @param arguments The command line: the program, the scene file's
 * path, then the flags.
 */
Options readOptions(SceneFile& file, const CommandLine& arguments);

/**
 * Return the time --time names, 0 where the command line names none:
 * the time a program loads the scene file at.
 *
 * @param arguments The command line.
 */
double timeArgument(const CommandLine& arguments);

/**
 * Return a scene loaded again with the command line's settings applied
 * again and drawn at the options' drawn size, whatever size the file
 * now names.
 *
 * @param loaded The scene as loaded.
 * @param options The options of the run.
 */
SceneFile reloadedFile(SceneFile loaded, const Options& options);

} // namespace kodanuki
