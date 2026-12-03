#pragma once

#include "sdf/scene.h"
#include "syntax/parser.h"
#include "syntax/tiling.h"
#include "syntax/value.h"

#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace kodanuki {

/**
 * A binding of a block below the top level: a parameter, a loop
 * variable or a `let`.
 */
struct Binding {
	/**
	 * The name, as written in the parsed statements, which outlive the
	 * binding.
	 */
	const std::string* name;
	/**
	 * The value.
	 */
	Value value;
};

/**
 * A name a surface's compile looked up outside the surface and the
 * functions it called: in the running tile's bindings, the top level or
 * the bindings shared by a tile's block, found or not.
 */
struct OuterRead {
	/**
	 * The name.
	 */
	std::string name;
	/**
	 * Whether it was bound.
	 */
	bool bound;
	/**
	 * Its value where it was bound.
	 */
	Value value;
};

/**
 * A program compiled for a surface and its arguments, with the names it
 * read outside them while it compiled; it serves the same call again
 * while those names hold the same values.
 */
struct Specialisation {
	/**
	 * The program, as an index into the scene's programs.
	 */
	std::uint32_t program;
	/**
	 * The names read outside the surface, each once.
	 */
	std::vector<OuterRead> reads;
};

/**
 * A surface being compiled into a program of steps.
 */
struct Compiler {
	/**
	 * The program so far.
	 */
	Program program;
	/**
	 * The step that holds each constant, so each is held once.
	 */
	std::map<double, std::uint32_t> constants;
	/**
	 * The point the surface reads, as a list of three registers.
	 */
	Value point;
	/**
	 * The surface normal a pattern reads, as a list of three registers.
	 */
	Value normal;
	/**
	 * The names the surface read outside itself so far, each once.
	 */
	std::vector<OuterRead> reads;
};

/**
 * What is around a statement that emits shapes: the placement, the
 * paint, the coats and where the shapes go.
 */
struct Context {
	/**
	 * The linear part of the placement from the shape's space to world
	 * space, by rows.
	 */
	double linear[3][3];
	/**
	 * Where the shape's origin lands in world space.
	 */
	double origin[3];
	/**
	 * What the shape's distance is multiplied by: the smallest scale,
	 * so the distance never grows past the true one.
	 */
	double stretch;
	/**
	 * The material, or -1 for the default grey.
	 */
	std::int32_t material;
	/**
	 * The coats, innermost first, as indices into the scene's coats.
	 */
	std::vector<std::uint32_t> coats;
	/**
	 * The rules the shapes say, Rule bits or'ed.
	 */
	std::uint8_t rules;
	/**
	 * The groups the shapes belong to, one bit per group.
	 */
	std::uint64_t groups;
	/**
	 * Where emitted nodes go: a join's children, or the scene's objects
	 * where it is null.
	 */
	std::vector<std::uint32_t>* sink;
};

/**
 * The files a scene was read from, with their statements, which
 * locations and definitions point into.
 */
struct ParsedFiles {
	/**
	 * The paths of the files read.
	 */
	std::list<std::string> files;
	/**
	 * The statements of every file read.
	 */
	std::list<std::vector<Statement>> trees;
	/**
	 * A key of every file's path and text, in the order they were read.
	 */
	std::uint64_t key;
};

/**
 * The state of a scene while its files run.
 */
struct Evaluator {
	/**
	 * The geometry being built.
	 */
	Scene& scene;
	/**
	 * The looks being built.
	 */
	Looks& looks;
	/**
	 * The lighting being built.
	 */
	Lighting& lighting;
	/**
	 * The shot being built.
	 */
	Shot& shot;
	/**
	 * The files read and their statements; null while a tile runs, which
	 * reads no file.
	 */
	std::shared_ptr<ParsedFiles> parsed;
	/**
	 * The files already imported, which are not read again.
	 */
	std::set<std::string> imported;
	/**
	 * The surfaces, shapes and functions, by name.
	 */
	std::unordered_map<std::string, const Statement*> definitions;
	/**
	 * The bindings of the file's top level, or of the running tile's own
	 * top level.
	 */
	Scope top;
	/**
	 * The bindings of the blocks below the top level, the innermost
	 * block's last; each name is bound once in its block.
	 */
	std::vector<Binding> locals;
	/**
	 * Where each block below the top level starts in the locals, the
	 * innermost last; empty at the top level.
	 */
	std::vector<std::size_t> blocks;
	/**
	 * The bindings a running tile reads below its own top level, shared
	 * with every tile of its block and never changed; null outside a tile.
	 */
	const Scope* shared;
	/**
	 * The bindings of the running tile, `tile`, `tile_origin` and
	 * `tile_step`, which its body and every definition it calls read
	 * below their own locals; null outside a tile.
	 */
	const Scope* tile;
	/**
	 * The first block below the top level the running definition sees,
	 * as an index into the blocks.
	 */
	std::size_t base;
	/**
	 * The surface being compiled, or null while shapes are built.
	 */
	Compiler* compiler;
	/**
	 * Whether the running definition is a function, which reads the top
	 * level but binds nothing there, and emits nothing.
	 */
	bool isolated;
	/**
	 * Whether the running surface or function has returned.
	 */
	bool returned;
	/**
	 * What it returned.
	 */
	Value result;
	/**
	 * Whether the running shape or tile body has met a bare `return;`,
	 * which skips the rest of it.
	 */
	bool ended;
	/**
	 * The programs compiled for each surface and distinct set of
	 * arguments, by a key of the surface and its arguments: numbers, and
	 * lists whose leaves are all numbers, count by their shape alone (they
	 * are passed when the shape runs), every other argument by its value.
	 * A key holds one program for each set of values of the names its
	 * compiles read outside the surface.
	 */
	std::map<std::string, std::vector<Specialisation>> specialised;
	/**
	 * The default grey material once it is made, or -1.
	 */
	std::int32_t defaultMaterial;
	/**
	 * Whether the file has read the name `time`.
	 */
	bool timed;
	/**
	 * Whether a tile is running: it may make no material, coat or group,
	 * say no rule and hold no setting or import.
	 */
	bool tiled;
	/**
	 * What a running tile read: the names of the top level it looked up,
	 * found or not, the eye's steps and bands, and its tolerance.
	 */
	NotedReads reads;
	/**
	 * The camera's eye that `eye(step)` snaps: the file's camera's once a
	 * camera block has run, the frame's camera's in a tile; none before.
	 */
	std::optional<math::Vector> eye;
	/**
	 * The `print` calls that have printed in this load or tile run.
	 */
	std::set<const Expression*> printed;
};

/**
 * A scene file as loaded: the scene, or the error that stopped it.
 */
struct LoadedScene {
	/**
	 * The scene; empty where the load met an error.
	 */
	SceneFile file;
	/**
	 * The first error as `file:line:column: message`, empty where the
	 * scene loaded.
	 */
	std::string error;
};

/**
 * Run a scene file and everything it imports, and return its
 * geometry, looks, lighting and shot, or the first error.
 *
 * Every long hard union at the top of an object is then cut into
 * objects of its own (unionParts), and every object is compiled into
 * one program. The first error stops the load and comes back as
 * `file:line:column: message`, with an empty scene. The file starts
 * with one binding at its top level, `time`, which no `let` may
 * change; SceneFile.timed says whether the file read it, and is set
 * for a file with tiles, whose tiles may read it.
 *
 * A `tiles` block at the top level runs no tile: it keeps a snapshot of
 * the definitions and bindings where it stands
 * (Scene::tiles), from which evaluatedTile() runs each tile later. Its
 * body may not hold settings, imports, definitions or other tiles, nor
 * make materials or coats, say rules or put shapes in groups; the load
 * refuses what it can see of these in the body, and a running tile
 * refuses the rest.
 *
 * @param path The file.
 * @param time The number `time` is bound to: 0 for a still, a frame's
 *        time for a frame of a clip.
 */
LoadedScene loadScene(const std::string& path, double time);

/**
 * Return the context of the top level of a file: no placement, the
 * default material, no coats, shapes going to the scene's objects.
 */
Context rootContext();

/**
 * Return an error for an object whose program has more than 65535 steps,
 * empty where none has.
 *
 * @param scene The scene.
 * @param path The file, for the error.
 */
std::string longObjectError(const Scene& scene, const std::string& path);

}
