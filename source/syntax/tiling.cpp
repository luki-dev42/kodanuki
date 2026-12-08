#include "syntax/tiling.h"

#include "syntax/builtins.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/looks.h"
#include "syntax/parser.h"
#include "syntax/placement.h"
#include "syntax/settings.h"
#include "syntax/statements.h"
#include "syntax/value.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace kodanuki {

struct TileGrid {
	std::vector<double> step;
	std::int64_t from[3];
	std::int64_t to[3];
};

static double snappedAxis(double x, double step) {
	return (std::floor(x / step) + 0.5) * step;
}

math::Vector snappedEye(const math::Vector& eye, double step) {
	return { snappedAxis(eye.x, step), snappedAxis(eye.y, step), snappedAxis(eye.z, step) };
}

std::size_t bandIndex(const std::vector<double>& point, const std::vector<double>& radii, const math::Vector& snapped) {
	const double dx       = point[0] - snapped.x;
	const double dy       = point[1] - snapped.y;
	const double dz       = point.size() == 3 ? point[2] - snapped.z : 0;
	const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
	return std::size_t(std::count_if(radii.begin(), radii.end(), [&](double radius) {
		return distance >= radius;
	}));
}

std::size_t bandOfRead(const BandRead& band, const math::Vector& eye, const math::Vector& corner) {
	std::vector<double> point = band.point;
	const double offsets[3]   = { corner.x, corner.y, corner.z };
	for (std::size_t axis = 0; axis < point.size(); ++axis) {
		point[axis] += offsets[axis];
	}
	return bandIndex(point, band.radii, snappedEye(eye, band.step));
}

NotedReads noReads() {
	return NotedReads {
		.names     = {},
		.eyeSteps  = {},
		.bands     = {},
		.tolerance = false,
	};
}

bool operator<(const BandRead& a, const BandRead& b) {
	return std::tie(a.step, a.point, a.radii) < std::tie(b.step, b.point, b.radii);
}

bool operator<(const NotedReads& a, const NotedReads& b) {
	return std::tie(a.names, a.eyeSteps, a.bands, a.tolerance) < std::tie(b.names, b.eyeSteps, b.bands, b.tolerance);
}

static const Expression* foundCall(const Expression& expression, bool (*sought)(const Expression&)) {
	if (sought(expression)) {
		return &expression;
	}
	for (const Expression& item : expression.items) {
		if (const Expression* found = foundCall(item, sought)) {
			return found;
		}
	}
	return nullptr;
}

static bool materialMaking(const Expression& expression) {
	return expression.kind == ExpressionKind::Call && makesMaterial(expression.builtin);
}

static std::string statementRefusal(const Statement& statement) {
	switch (statement.kind) {
		case StatementKind::Import: return "import";
		case StatementKind::Function:
		case StatementKind::Surface:
		case StatementKind::Shape: return "define a function, a surface or a shape";
		case StatementKind::Setting: return "hold settings";
		case StatementKind::Tiles: return "hold tiles";
		default: break;
	}

	return {};
}

static std::string modifierRefusal(const Statement& statement, const Expression& modifier) {
	if (statement.kind != StatementKind::Place) {
		return {};
	}
	if (modifier.modifier == ModifierWord::Rule) {
		return "say rules";
	}
	return modifier.modifier == ModifierWord::Group ? "put shapes in a group" : "";
}

static bool coatMaking(const Expression& expression) {
	return expression.modifier == ModifierWord::Coat && makesCoat(expression);
}

static void checkTileBody(const std::vector<Statement>& body);

static void checkTileExpression(const Statement& statement, const Expression& expression) {
	const std::string modifier = modifierRefusal(statement, expression);
	if (!modifier.empty()) {
		fail(expression.location, "tiles may not " + modifier);
		return;
	}
	if (const Expression* material = foundCall(expression, materialMaking)) {
		fail(material->location, "tiles may not make a material");
		return;
	}
	if (const Expression* coat = foundCall(expression, coatMaking)) {
		fail(coat->location, "tiles may only use coats made before them");
	}
}

static void checkTileStatement(const Statement& statement) {
	const std::string refused = statementRefusal(statement);
	if (!refused.empty()) {
		fail(statement.location, "tiles may not " + refused);
		return;
	}
	for (const Expression& expression : statement.expressions) {
		checkTileExpression(statement, expression);
	}
	checkTileBody(statement.body);
}

static void checkTileBody(const std::vector<Statement>& body) {
	for (const Statement& statement : body) {
		if (failed()) {
			return;
		}
		checkTileStatement(statement);
	}
}

static bool positiveStep(const std::vector<double>& step) {
	for (const double side : step) {
		if (!(side > 0 && std::isfinite(side))) {
			return false;
		}
	}
	return true;
}

static bool tileArguments(const Arguments& arguments) {
	if (!arguments.positional.empty() || !arguments.named.contains("step")) {
		return false;
	}
	return std::all_of(arguments.named.begin(), arguments.named.end(), [](const auto& named) {
		return named.first == "step" || named.first == "from" || named.first == "to";
	});
}

static bool wholeIndex(const Value& value) {
	return isKnown(value) && std::floor(value.number) == value.number && std::abs(value.number) <= double(highestTile);
}

static bool tileBound(const Value& value) {
	return value.kind == ValueKind::List && value.items.size() == 3 && std::all_of(value.items.begin(), value.items.end(), wholeIndex);
}

static TileGrid boundedGrid(const Arguments& arguments, const Location& location, TileGrid grid) {
	if (arguments.named.contains("from") != arguments.named.contains("to")) {
		fail(location, "tiles take from and to together");
		return grid;
	}
	if (!arguments.named.contains("from")) {
		return grid;
	}
	const Value& from = arguments.named.at("from");
	const Value& to   = arguments.named.at("to");
	if (!tileBound(from) || !tileBound(to)) {
		fail(location, "a tile's from and to are 3 whole numbers each");
		return grid;
	}
	for (std::size_t axis = 0; axis < 3; ++axis) {
		grid.from[axis] = std::int64_t(from.items[axis].number);
		grid.to[axis]   = std::int64_t(to.items[axis].number);
		if (grid.from[axis] > grid.to[axis]) {
			fail(location, "a tile's from is at most its to along x, y and z");
			return grid;
		}
	}
	return grid;
}

static Expression unboundCall(const Expression& call) {
	Expression grid = call;
	grid.items.clear();
	grid.names.clear();
	for (std::size_t i = 0; i < call.items.size(); ++i) {
		if (call.names[i] != "bound") {
			grid.items.push_back(call.items[i]);
			grid.names.push_back(call.names[i]);
		}
	}
	return grid;
}

static TileGrid tileGrid(Evaluator& evaluator, const Expression& call) {
	const Arguments arguments = evaluateArguments(evaluator, unboundCall(call));

	TileGrid grid = {
		.step = { 1, 1, 1 },
		.from = { lowestTile, lowestTile, lowestTile },
		.to   = { highestTile, highestTile, highestTile },
	};

	if (!tileArguments(arguments)) {
		fail(call.location, "tiles take a step");
		return grid;
	}
	grid.step = vector3(arguments.named.at("step"), call.location);
	if (!positiveStep(grid.step)) {
		fail(call.location, "a tile's step is above 0 along x, y and z");
	}
	return boundedGrid(arguments, call.location, grid);
}

static TileBlock tileBlock(const Evaluator& evaluator, const Statement& tiles, const TileGrid& grid) {
	const TileSnapshot snapshot = {
		.block           = &tiles,
		.parsed          = evaluator.parsed,
		.definitions     = evaluator.definitions,
		.scope           = evaluator.top,
		.defaultMaterial = evaluator.defaultMaterial,
	};

	const TileReads reads = {
		.names = {},
	};

	return TileBlock {
		.step     = { grid.step[0], grid.step[1], grid.step[2] },
		.from     = { grid.from[0], grid.from[1], grid.from[2] },
		.to       = { grid.to[0], grid.to[1], grid.to[2] },
		.source   = 0,
		.bindings = bindingKeys(evaluator.top),
		.reads    = std::make_shared<TileReads>(reads),
		.snapshot = std::make_shared<const TileSnapshot>(snapshot),
	};
}

void runTiles(Evaluator& evaluator, const Statement& tiles, const Context& context) {
	if (evaluator.compiler || evaluator.tiled || context.sink || !evaluator.blocks.empty()) {
		fail(tiles.location, "tiles stand at the top level of a file");
		return;
	}
	checkTileBody(tiles.body);
	const TileGrid grid = tileGrid(evaluator, tiles.expressions[0]);
	if (failed()) {
		return;
	}
	defaultMaterial(evaluator);
	evaluator.scene.tiles.push_back(tileBlock(evaluator, tiles, grid));
	const TileLeaves none = {
		.leaves = {},
	};

	evaluator.scene.tileLeaves = std::make_shared<TileLeaves>(none);
}

static std::vector<double> tileOrigin(const TileBlock& block, const TilePlace& place) {
	return { block.step[0] * double(place.index[0]), block.step[1] * double(place.index[1]), block.step[2] * double(place.index[2]) };
}

static Scope tileScope(const TileBlock& block, const TilePlace& place, double tolerance) {
	const std::vector<double> index = { double(place.index[0]), double(place.index[1]), double(place.index[2]) };
	const std::vector<double> step  = { block.step[0], block.step[1], block.step[2] };
	Scope scope;
	scope["tile"]        = numbersValue(index);
	scope["tile_origin"] = numbersValue(tileOrigin(block, place));
	scope["tile_step"]   = numbersValue(step);
	scope["tolerance"]   = numberValue(tolerance);
	return scope;
}

static Context tileContext(const TileBlock& block, const TilePlace& place) {
	return composed(rootContext(), translation(tileOrigin(block, place)));
}

static TileContent failedTile(const std::string& error) {
	return TileContent {
		.scene = emptySceneFile().scene,
		.reads = noReads(),
		.error = error,
	};
}

const Location& tileBlockLocation(const TileBlock& block) {
	return block.snapshot->block->location;
}

static Evaluator tileEvaluator(SceneFile& file, const TileSnapshot& snapshot, const Scope& names, const math::Vector& eye) {
	return Evaluator {
		.scene           = file.scene,
		.looks           = file.looks,
		.lighting        = file.lighting,
		.shot            = file.shot,
		.parsed          = nullptr,
		.imported        = {},
		.definitions     = snapshot.definitions,
		.top             = {},
		.locals          = {},
		.blocks          = { 0 },
		.shared          = &snapshot.scope,
		.tile            = &names,
		.base            = 0,
		.compiler        = nullptr,
		.isolated        = false,
		.returned        = false,
		.result          = numberValue(0),
		.ended           = false,
		.specialised     = {},
		.defaultMaterial = snapshot.defaultMaterial,
		.timed           = false,
		.tiled           = true,
		.reads           = noReads(),
		.eye             = eye,
		.printed         = {},
	};
}

TileContent evaluatedTile(const Scene& scene, const TilePlace& place, const TileView& view) {
	takenFailure();
	const TileBlock& block       = scene.tiles[place.block];
	const TileSnapshot& snapshot = *block.snapshot;
	SceneFile file               = emptySceneFile();
	const Scope names            = tileScope(block, place, view.tolerance);
	Evaluator evaluator          = tileEvaluator(file, snapshot, names, view.eye);
	runBlock(evaluator, snapshot.block->body, tileContext(block, place));
	if (failed()) {
		return failedTile(takenFailure());
	}
	file.scene.objects        = unionParts(file.scene);
	file.scene.objectPrograms = objectPrograms(file.scene);
	const std::string tooLong = longObjectError(file.scene, *snapshot.block->location.file);
	if (!tooLong.empty()) {
		return failedTile(tooLong);
	}
	return TileContent {
		.scene = std::move(file.scene),
		.reads = std::move(evaluator.reads),
		.error = {},
	};
}

static const Expression* boundExpression(const TileBlock& block) {
	const Expression& call = block.snapshot->block->expressions[0];
	for (std::size_t i = 0; i < call.items.size(); ++i) {
		if (call.names[i] == "bound") {
			return &call.items[i];
		}
	}
	return nullptr;
}

bool boundedBlock(const TileBlock& block) {
	return boundExpression(block) != nullptr;
}

static TileBound failedBound(const std::string& error) {
	return TileBound {
		.low   = std::numeric_limits<double>::infinity(),
		.high  = -std::numeric_limits<double>::infinity(),
		.reads = noReads(),
		.error = error,
	};
}

static bool boundPair(const Value& value) {
	return value.kind == ValueKind::List && value.items.size() == 2 && std::all_of(value.items.begin(), value.items.end(), [](const Value& item) {
			   return isKnown(item) && !std::isnan(item.number);
		   });
}

static bool eyeRead(const NotedReads& reads) {
	return !reads.eyeSteps.empty() || !reads.bands.empty();
}

static void checkedBoundValue(const Value& value, const NotedReads& reads, const Location& location) {
	if (failed()) {
		return;
	}
	if (eyeRead(reads)) {
		fail(location, "a tile's bound may not read eye or eye_band");
		return;
	}
	if (!boundPair(value)) {
		fail(location, "a tile's bound is 2 numbers, [low, high]");
	}
}

TileBound evaluatedBound(const Scene& scene, const TilePlace& place, double tolerance) {
	takenFailure();
	const TileBlock& block  = scene.tiles[place.block];
	const Expression* bound = boundExpression(block);
	SceneFile file          = emptySceneFile();
	const Scope names       = tileScope(block, place, tolerance);
	const math::Vector eye  = { 0, 0, 0 };
	Evaluator evaluator     = tileEvaluator(file, *block.snapshot, names, eye);
	const Value value       = evaluateExpression(evaluator, *bound);
	checkedBoundValue(value, evaluator.reads, bound->location);
	if (failed()) {
		return failedBound(takenFailure());
	}
	return TileBound {
		.low   = value.items[0].number,
		.high  = value.items[1].number,
		.reads = std::move(evaluator.reads),
		.error = {},
	};
}

}
