#include "syntax/statements.h"

#include "syntax/builtins.h"
#include "syntax/emit.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/parser.h"
#include "syntax/scope.h"
#include "syntax/settings.h"
#include "syntax/tiling.h"
#include "syntax/value.h"

#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

void refusedInTiles(const Evaluator& evaluator, const Location& location, const std::string& what) {
	if (evaluator.tiled) {
		fail(location, "tiles may not " + what);
	}
}

static std::string directoryOf(const std::string& path) {
	const std::size_t slash = path.find_last_of('/');
	return slash == std::string::npos ? "" : path.substr(0, slash + 1);
}

static std::string importedPath(const std::string& from, const std::string& path) {
	return path.starts_with('/') ? path : directoryOf(from) + path;
}

struct LoopLevel {
	const Statement& loop;
	std::size_t level;
};

struct LoopItem {
	const Statement& loop;
	std::size_t level;
	const Value& value;
};

static void runLoopLevel(Evaluator& evaluator, const LoopLevel& at, const Context& context);

static void runLoopItem(Evaluator& evaluator, const LoopItem& item, const Context& context) {
	openBlock(evaluator);
	bindLocal(evaluator, item.loop.names[item.level], item.value);
	if (item.level + 1 == item.loop.names.size()) {
		runBlock(evaluator, item.loop.body, context);
	}
	if (item.level + 1 < item.loop.names.size()) {
		const LoopLevel level = {
			.loop  = item.loop,
			.level = item.level + 1,
		};

		runLoopLevel(evaluator, level, context);
	}
	closeBlock(evaluator);
}

static void runLoopLevel(Evaluator& evaluator, const LoopLevel& at, const Context& context) {
	for (const Value& value : loopValues(evaluator, at.loop.expressions[at.level])) {
		if (failed() || evaluator.ended || evaluator.returned) {
			return;
		}

		const LoopItem item = {
			.loop  = at.loop,
			.level = at.level,
			.value = value,
		};

		runLoopItem(evaluator, item, context);
	}
}

static void runLoop(Evaluator& evaluator, const Statement& loop, const Context& context) {
	const LoopLevel first = {
		.loop  = loop,
		.level = 0,
	};

	runLoopLevel(evaluator, first, context);
}

static void runIf(Evaluator& evaluator, const Statement& branch, const Context& context) {
	const Value condition = evaluateExpression(evaluator, branch.expressions[0]);
	expectNumber(condition, branch.location);
	if (failed()) {
		return;
	}
	if (!isKnown(condition)) {
		runUnknownIf(evaluator, branch, condition);
		return;
	}
	if (condition.number != 0) {
		runScoped(evaluator, branch.body, context);
	}
}

static bool isBuiltin(const std::string& name) {
	return builtinOf(name) != Builtin::None || name == "coat" || name == "pi";
}

static void define(Evaluator& evaluator, const Statement& statement) {
	if (reservedWord(statement.text)) {
		fail(statement.location, statement.text + " is a built-in and cannot be defined");
		return;
	}
	if (!evaluator.blocks.empty()) {
		fail(statement.location, "surface, shape and function are defined at the top of a file");
		return;
	}
	if (evaluator.definitions.contains(statement.text)) {
		fail(statement.location, statement.text + " is defined twice");
		return;
	}
	evaluator.definitions[statement.text] = &statement;
}

static bool computing(const Evaluator& evaluator) {
	return evaluator.compiler || evaluator.isolated;
}

static bool building(const Evaluator& evaluator, const Context& context) {
	return !computing(evaluator) && (evaluator.tiled || context.sink);
}

static std::string returnRefusal(const Evaluator& evaluator, const Statement& statement, const Context& context) {
	const bool bare = statement.expressions.empty();
	if (computing(evaluator)) {
		return bare ? "a surface or a function must return a value" : "";
	}
	if (building(evaluator, context)) {
		return bare ? "" : "a shape or a tile body returns no value";
	}
	return "return belongs in a surface, a function, a shape or a tile body";
}

static void runReturn(Evaluator& evaluator, const Statement& statement, const Context& context) {
	const std::string refused = returnRefusal(evaluator, statement, context);
	if (!refused.empty()) {
		fail(statement.location, refused);
		return;
	}
	if (statement.expressions.empty()) {
		evaluator.ended = true;
		return;
	}
	evaluator.result   = evaluateExpression(evaluator, statement.expressions[0]);
	evaluator.returned = true;
}

static std::string letRefusal(const Evaluator& evaluator, const std::string& name) {
	if (name == "time") {
		return "time belongs to the clip and cannot be changed";
	}
	const bool top = evaluator.blocks.empty();
	if (top && isBuiltin(name)) {
		return name + " is a built-in and cannot be bound";
	}
	return top && tileBinding(name) ? name + " belongs to the tiles and may not be bound at the top level" : "";
}

static Value letValue(Evaluator& evaluator, const Statement& statement) {
	if (growsItself(statement)) {
		return grownItself(evaluator, statement.expressions[0]);
	}
	return evaluateExpression(evaluator, statement.expressions[0]);
}

static const Value* reboundPlace(Evaluator& evaluator, const std::string& name) {
	if (const Value* found = boundPlace(evaluator, name)) {
		return found;
	}
	return bindsLocally(evaluator) ? nullptr : sharedName(evaluator, name);
}

static void checkKind(const Statement& statement, std::optional<ValueKind> before, const Value& value) {
	if (before && *before != value.kind && !failed()) {
		fail(statement.location, statement.text + " holds " + kindName(*before) + " and cannot be bound to " + kindName(value.kind));
	}
}

static void runLet(Evaluator& evaluator, const Statement& statement) {
	const std::string refused = letRefusal(evaluator, statement.text);
	if (!refused.empty()) {
		fail(statement.location, refused);
		return;
	}
	const Value* old                      = reboundPlace(evaluator, statement.text);
	const std::optional<ValueKind> before = old ? std::optional(old->kind) : std::nullopt;
	Value value                           = letValue(evaluator, statement);
	checkKind(statement, before, value);
	if (!failed()) {
		bind(evaluator, statement.text, std::move(value));
	}
}

static void runSettingStatement(Evaluator& evaluator, const Statement& statement) {
	expectBuilding(evaluator, statement);
	refusedInTiles(evaluator, statement.location, "hold settings");
	if (failed()) {
		return;
	}
	runSetting(evaluator, statement);
}

static void runStatement(Evaluator& evaluator, const Statement& statement, const Context& context) {
	if (failed() || evaluator.ended || evaluator.returned) {
		return;
	}
	switch (statement.kind) {
		case StatementKind::Import: return runFile(evaluator, importedPath(*statement.location.file, statement.text), statement.location);
		case StatementKind::Let: return runLet(evaluator, statement);
		case StatementKind::For: return runLoop(evaluator, statement, context);
		case StatementKind::If: return runIf(evaluator, statement, context);
		case StatementKind::Return: return runReturn(evaluator, statement, context);
		case StatementKind::Surface: return define(evaluator, statement);
		case StatementKind::Shape: return define(evaluator, statement);
		case StatementKind::Function: return define(evaluator, statement);
		case StatementKind::Setting: return runSettingStatement(evaluator, statement);
		case StatementKind::Place: return runPlace(evaluator, statement, context);
		case StatementKind::Join: return runJoin(evaluator, statement, context);
		case StatementKind::Call: return runCall(evaluator, statement, context);
		case StatementKind::Tiles: return runTiles(evaluator, statement, context);
	}
}

void runBlock(Evaluator& evaluator, const std::vector<Statement>& body, const Context& context) {
	for (const Statement& statement : body) {
		runStatement(evaluator, statement, context);
	}
}

static std::string readText(const std::string& path, const Location& location) {
	std::ifstream in(path);
	if (!in) {
		fail(location, "cannot read " + path);
		return {};
	}
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

void runFile(Evaluator& evaluator, const std::string& path, const Location& location) {
	refusedInTiles(evaluator, location, "import");
	if (failed() || evaluator.imported.contains(path)) {
		return;
	}
	evaluator.imported.insert(path);
	const std::string text = readText(path, location);
	if (failed()) {
		return;
	}
	ParsedFiles& parsed = *evaluator.parsed;
	parsed.key          = textKey(textKey(parsed.key, path), text);
	parsed.files.push_back(path);
	parsed.trees.push_back(parseSource(text, &parsed.files.back()));
	runBlock(evaluator, parsed.trees.back(), rootContext());
}

}
