#include "syntax/evaluator.h"

#include "syntax/failure.h"
#include "syntax/parser.h"
#include "syntax/settings.h"
#include "syntax/statements.h"
#include "syntax/value.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace kodanuki {

Context rootContext() {
	return Context {
		.linear = {
			{ 1, 0, 0 },
			{ 0, 1, 0 },
			{ 0, 0, 1 },
		},

		.origin   = { 0, 0, 0 },
		.stretch  = 1,
		.material = -1,
		.coats    = {},
		.rules    = 0,
		.groups   = 0,
		.sink     = nullptr,
	};
}

static bool hasSun(const Lighting& lighting) {
	for (const Light& light : lighting.lights) {
		if (light.kind == LightKind::Sun) {
			return true;
		}
	}
	return false;
}

static std::string sceneError(const SceneFile& file, const std::string& path) {
	if (file.scene.objects.empty() && file.scene.tiles.empty()) {
		return path + ": the scene has no shapes";
	}
	if (file.lighting.sky.kind == SkyKind::Physical && !hasSun(file.lighting)) {
		return path + ": a physical sky is lit by a sun light";
	}
	return {};
}

std::string longObjectError(const Scene& scene, const std::string& path) {
	for (const Program& program : scene.objectPrograms) {
		if (program.steps.size() > mostProgramSteps) {
			return path + ": " + program.name + " has more than 65535 steps";
		}
	}
	return {};
}

static LoadedScene failedLoad(const std::string& error) {
	return LoadedScene {
		.file  = emptySceneFile(),
		.error = error,
	};
}

static Scope timedScope(double time) {
	Scope scope;
	scope["time"] = numberValue(time);
	return scope;
}

LoadedScene loadScene(const std::string& path, double time) {
	takenFailure();
	SceneFile file = emptySceneFile();
	Scene& scene   = file.scene;

	const ParsedFiles parsed = {
		.files = {},
		.trees = {},
		.key   = 0,
	};

	Evaluator evaluator = {
		.scene           = scene,
		.looks           = file.looks,
		.lighting        = file.lighting,
		.shot            = file.shot,
		.parsed          = std::make_shared<ParsedFiles>(parsed),
		.imported        = {},
		.definitions     = {},
		.top             = timedScope(time),
		.locals          = {},
		.blocks          = {},
		.shared          = nullptr,
		.tile            = nullptr,
		.base            = 0,
		.compiler        = nullptr,
		.isolated        = false,
		.returned        = false,
		.result          = numberValue(0),
		.ended           = false,
		.specialised     = {},
		.defaultMaterial = -1,
		.timed           = false,
		.tiled           = false,
		.reads           = noReads(),
		.eye             = std::nullopt,
		.printed         = {},
	};

	const Location start = {
		.file   = nullptr,
		.line   = 1,
		.column = 1,
	};

	runFile(evaluator, path, start);
	if (failed()) {
		return failedLoad(takenFailure());
	}
	const std::string error = sceneError(file, path);
	if (!error.empty()) {
		return failedLoad(error);
	}
	scene.objects             = unionParts(scene);
	scene.objectPrograms      = objectPrograms(scene);
	const std::string tooLong = longObjectError(scene, path);
	if (!tooLong.empty()) {
		return failedLoad(tooLong);
	}
	for (TileBlock& block : scene.tiles) {
		block.source = evaluator.parsed->key;
	}
	file.timed = evaluator.timed || !scene.tiles.empty();

	return LoadedScene {
		.file  = std::move(file),
		.error = {},
	};
}

}
