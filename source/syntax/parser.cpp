#include "syntax/parser.h"

#include "syntax/failure.h"
#include "syntax/lexer.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kodanuki {

struct Parser {
	const std::vector<Token>& tokens;
	std::size_t at;
};

static const Token& peekToken(const Parser& parser, std::size_t ahead) {
	const std::size_t last  = parser.tokens.size() - 1;
	const std::size_t index = failed() ? last : std::min(parser.at + ahead, last);
	return parser.tokens[index];
}

static const Token& takeToken(Parser& parser) {
	const Token& token = peekToken(parser, 0);
	parser.at += 1;
	return token;
}

static bool isSymbol(const Token& token, const char* text) {
	return token.kind == TokenKind::Symbol && token.text == text;
}

static bool isName(const Token& token, const char* text) {
	return token.kind == TokenKind::Name && token.text == text;
}

static bool accept(Parser& parser, const char* symbol) {
	if (!isSymbol(peekToken(parser, 0), symbol)) {
		return false;
	}
	parser.at += 1;
	return true;
}

static void expect(Parser& parser, const char* symbol) {
	if (!accept(parser, symbol)) {
		fail(peekToken(parser, 0).location, std::string("expected '") + symbol + "'");
	}
}

static void expectWord(Parser& parser, const char* word) {
	if (!isName(peekToken(parser, 0), word)) {
		fail(peekToken(parser, 0).location, std::string("expected '") + word + "'");
	}
	parser.at += 1;
}

static std::string expectName(Parser& parser) {
	const Token& token = peekToken(parser, 0);
	if (token.kind != TokenKind::Name) {
		fail(token.location, "expected a name");
	}
	parser.at += 1;
	return token.text;
}

static bool continues(Parser& parser, const char* close) {
	if (accept(parser, ",")) {
		return !accept(parser, close);
	}
	expect(parser, close);
	return false;
}

static Expression parseExpression(Parser& parser);

static Expression makeExpression(ExpressionKind kind, const Location& location, const std::string& text) {
	return Expression {
		.kind     = kind,
		.location = location,
		.text     = text,
		.number   = 0,
		.builtin  = Builtin::None,
		.modifier = ModifierWord::None,
		.effect   = EffectWord::None,
		.mask     = MaskWord::None,
		.items    = {},
		.names    = {},
	};
}

static LanguageWord languageWord(const char* text, WordRole role, std::uint8_t value) {
	return LanguageWord {
		.text  = text,
		.role  = role,
		.value = value,
	};
}

static const std::vector<LanguageWord>& languageWords() {
	static const std::vector<LanguageWord> words = {
		languageWord("import", WordRole::Keyword, std::uint8_t(Keyword::Import)),
		languageWord("let", WordRole::Keyword, std::uint8_t(Keyword::Let)),
		languageWord("for", WordRole::Keyword, std::uint8_t(Keyword::For)),
		languageWord("if", WordRole::Keyword, std::uint8_t(Keyword::If)),
		languageWord("return", WordRole::Keyword, std::uint8_t(Keyword::Return)),
		languageWord("surface", WordRole::Keyword, std::uint8_t(Keyword::Surface)),
		languageWord("shape", WordRole::Keyword, std::uint8_t(Keyword::Shape)),
		languageWord("function", WordRole::Keyword, std::uint8_t(Keyword::Function)),
		languageWord("with", WordRole::Keyword, std::uint8_t(Keyword::With)),
		languageWord("sqrt", WordRole::Builtin, std::uint8_t(Builtin::SquareRoot)),
		languageWord("abs", WordRole::Builtin, std::uint8_t(Builtin::Absolute)),
		languageWord("floor", WordRole::Builtin, std::uint8_t(Builtin::Floor)),
		languageWord("sin", WordRole::Builtin, std::uint8_t(Builtin::Sine)),
		languageWord("cos", WordRole::Builtin, std::uint8_t(Builtin::Cosine)),
		languageWord("sign", WordRole::Builtin, std::uint8_t(Builtin::Sign)),
		languageWord("atan2", WordRole::Builtin, std::uint8_t(Builtin::ArcTangent)),
		languageWord("pow", WordRole::Builtin, std::uint8_t(Builtin::Power)),
		languageWord("min", WordRole::Builtin, std::uint8_t(Builtin::Minimum)),
		languageWord("max", WordRole::Builtin, std::uint8_t(Builtin::Maximum)),
		languageWord("clamp", WordRole::Builtin, std::uint8_t(Builtin::Clamp)),
		languageWord("mix", WordRole::Builtin, std::uint8_t(Builtin::Mix)),
		languageWord("select", WordRole::Builtin, std::uint8_t(Builtin::Select)),
		languageWord("dot", WordRole::Builtin, std::uint8_t(Builtin::Dot)),
		languageWord("cross", WordRole::Builtin, std::uint8_t(Builtin::Cross)),
		languageWord("length", WordRole::Builtin, std::uint8_t(Builtin::Length)),
		languageWord("normalize", WordRole::Builtin, std::uint8_t(Builtin::Normalize)),
		languageWord("all", WordRole::Builtin, std::uint8_t(Builtin::All)),
		languageWord("any", WordRole::Builtin, std::uint8_t(Builtin::Any)),
		languageWord("count", WordRole::Builtin, std::uint8_t(Builtin::Count)),
		languageWord("append", WordRole::Builtin, std::uint8_t(Builtin::Append)),
		languageWord("join", WordRole::Builtin, std::uint8_t(Builtin::Join)),
		languageWord("linear", WordRole::Builtin, std::uint8_t(Builtin::Linear)),
		languageWord("smooth", WordRole::Builtin, std::uint8_t(Builtin::Smooth)),
		languageWord("hash", WordRole::Builtin, std::uint8_t(Builtin::Hash)),
		languageWord("noise", WordRole::Builtin, std::uint8_t(Builtin::Noise)),
		languageWord("fbm", WordRole::Builtin, std::uint8_t(Builtin::FractalNoise)),
		languageWord("eye", WordRole::Builtin, std::uint8_t(Builtin::Eye)),
		languageWord("eye_band", WordRole::Builtin, std::uint8_t(Builtin::EyeBand)),
		languageWord("network", WordRole::Builtin, std::uint8_t(Builtin::Network)),
		languageWord("nearest", WordRole::Builtin, std::uint8_t(Builtin::Nearest)),
		languageWord("within", WordRole::Builtin, std::uint8_t(Builtin::Within)),
		languageWord("matte", WordRole::Builtin, std::uint8_t(Builtin::Matte)),
		languageWord("plastic", WordRole::Builtin, std::uint8_t(Builtin::Plastic)),
		languageWord("metal", WordRole::Builtin, std::uint8_t(Builtin::Metal)),
		languageWord("glass", WordRole::Builtin, std::uint8_t(Builtin::Glass)),
		languageWord("portal", WordRole::Builtin, std::uint8_t(Builtin::Portal)),
		languageWord("world", WordRole::Builtin, std::uint8_t(Builtin::World)),
		languageWord("ramp", WordRole::Builtin, std::uint8_t(Builtin::Ramp)),
		languageWord("print", WordRole::Builtin, std::uint8_t(Builtin::Print)),
		languageWord("at", WordRole::Modifier, std::uint8_t(ModifierWord::At)),
		languageWord("turn", WordRole::Modifier, std::uint8_t(ModifierWord::Turn)),
		languageWord("scale", WordRole::Modifier, std::uint8_t(ModifierWord::Scale)),
		languageWord("paint", WordRole::Modifier, std::uint8_t(ModifierWord::Paint)),
		languageWord("coat", WordRole::Modifier, std::uint8_t(ModifierWord::Coat)),
		languageWord("rule", WordRole::Modifier, std::uint8_t(ModifierWord::Rule)),
		languageWord("group", WordRole::Modifier, std::uint8_t(ModifierWord::Group)),
		languageWord("tint", WordRole::Effect, std::uint8_t(EffectWord::Tint)),
		languageWord("shade", WordRole::Effect, std::uint8_t(EffectWord::Shade)),
		languageWord("rough", WordRole::Effect, std::uint8_t(EffectWord::Rough)),
		languageWord("polish", WordRole::Effect, std::uint8_t(EffectWord::Polish)),
		languageWord("wet", WordRole::Effect, std::uint8_t(EffectWord::Wet)),
		languageWord("glow", WordRole::Effect, std::uint8_t(EffectWord::Glow)),
		languageWord("bump", WordRole::Effect, std::uint8_t(EffectWord::Bump)),
		languageWord("above", WordRole::Mask, std::uint8_t(MaskWord::Above)),
		languageWord("below", WordRole::Mask, std::uint8_t(MaskWord::Below)),
		languageWord("facing", WordRole::Mask, std::uint8_t(MaskWord::Facing)),
		languageWord("inside", WordRole::Mask, std::uint8_t(MaskWord::Inside)),
		languageWord("along", WordRole::Mask, std::uint8_t(MaskWord::Along)),
		languageWord("merge", WordRole::Join, std::uint8_t(JoinWord::Merge)),
		languageWord("cut", WordRole::Join, std::uint8_t(JoinWord::Cut)),
		languageWord("clip", WordRole::Join, std::uint8_t(JoinWord::Clip)),
		languageWord("repeat", WordRole::Join, std::uint8_t(JoinWord::Repeat)),
		languageWord("render", WordRole::Setting, std::uint8_t(SettingWord::Render)),
		languageWord("camera", WordRole::Setting, std::uint8_t(SettingWord::Camera)),
		languageWord("grade", WordRole::Setting, std::uint8_t(SettingWord::Grade)),
		languageWord("clip", WordRole::Setting, std::uint8_t(SettingWord::Clip)),
		languageWord("clouds", WordRole::Setting, std::uint8_t(SettingWord::Clouds)),
		languageWord("stars", WordRole::Setting, std::uint8_t(SettingWord::Stars)),
		languageWord("sky", WordRole::Setting, std::uint8_t(SettingWord::Sky)),
		languageWord("light", WordRole::Setting, std::uint8_t(SettingWord::Light)),
	};

	return words;
}

static std::uint8_t wordValue(const std::string& text, WordRole role) {
	static const std::unordered_multimap<std::string, LanguageWord> index = [] {
		std::unordered_multimap<std::string, LanguageWord> words;
		for (const LanguageWord& word : languageWords()) {
			words.emplace(word.text, word);
		}
		return words;
	}();

	const auto [first, last] = index.equal_range(text);
	for (auto found = first; found != last; ++found) {
		if (found->second.role == role) {
			return found->second.value;
		}
	}
	return 0;
}

bool reservedWord(const std::string& name) {
	const bool called = wordValue(name, WordRole::Builtin) != 0 || wordValue(name, WordRole::Modifier) != 0;
	return name == "pi" || called || wordValue(name, WordRole::Effect) != 0 || wordValue(name, WordRole::Mask) != 0;
}

Builtin builtinOf(const std::string& name) {
	return Builtin(wordValue(name, WordRole::Builtin));
}

static bool isNamedArgument(const Parser& parser) {
	return peekToken(parser, 0).kind == TokenKind::Name && isSymbol(peekToken(parser, 1), "=");
}

static void parseArgument(Parser& parser, Expression& call) {
	if (!isNamedArgument(parser)) {
		call.names.push_back("");
		call.items.push_back(parseExpression(parser));
		return;
	}
	call.names.push_back(expectName(parser));
	expect(parser, "=");
	call.items.push_back(parseExpression(parser));
}

static void parseArguments(Parser& parser, Expression& call) {
	if (accept(parser, ")")) {
		return;
	}
	do {
		parseArgument(parser, call);
	} while (continues(parser, ")"));
}

static Expression parseLoopSource(Parser& parser);

static void parseFilter(Parser& parser, Expression& comprehension) {
	if (isName(peekToken(parser, 0), "if")) {
		parser.at += 1;
		comprehension.text = "if";
		comprehension.items.push_back(parseExpression(parser));
	}
}

static Expression parseComprehension(Parser& parser, Expression element) {
	Expression comprehension = makeExpression(ExpressionKind::Comprehension, element.location, "");
	comprehension.items.push_back(std::move(element));
	expectWord(parser, "for");
	do {
		comprehension.names.push_back(expectName(parser));
		expectWord(parser, "in");
		comprehension.items.push_back(parseLoopSource(parser));
	} while (accept(parser, ","));
	parseFilter(parser, comprehension);
	expect(parser, "]");
	return comprehension;
}

static Expression parseList(Parser& parser, const Location& location) {
	Expression list = makeExpression(ExpressionKind::List, location, "");
	if (accept(parser, "]")) {
		return list;
	}
	list.items.push_back(parseExpression(parser));
	if (isName(peekToken(parser, 0), "for")) {
		return parseComprehension(parser, std::move(list.items[0]));
	}
	while (continues(parser, "]")) {
		list.items.push_back(parseExpression(parser));
	}
	return list;
}

static void parseRecordField(Parser& parser, Expression& record) {
	const Token& token     = peekToken(parser, 0);
	const std::string name = expectName(parser);
	if (std::find(record.names.begin(), record.names.end(), name) != record.names.end()) {
		fail(token.location, "the field '" + name + "' is written twice");
	}
	expect(parser, "=");
	record.names.push_back(name);
	record.items.push_back(parseExpression(parser));
}

static Expression parseRecord(Parser& parser, const Location& location) {
	Expression record = makeExpression(ExpressionKind::Record, location, "");
	if (accept(parser, "}")) {
		return record;
	}
	do {
		parseRecordField(parser, record);
	} while (continues(parser, "}"));
	return record;
}

static Expression parseGroup(Parser& parser) {
	const Expression inner = parseExpression(parser);
	expect(parser, ")");
	return inner;
}

static Expression parsePrimary(Parser& parser) {
	const Token& token = takeToken(parser);
	switch (token.kind) {
		case TokenKind::Number: return Expression {
			.kind     = ExpressionKind::Number,
			.location = token.location,
			.text     = {},
			.number   = token.number,
			.builtin  = Builtin::None,
			.modifier = ModifierWord::None,
			.effect   = EffectWord::None,
			.mask     = MaskWord::None,
			.items    = {},
			.names    = {},
		};
		case TokenKind::Colour: return makeExpression(ExpressionKind::Colour, token.location, token.text);
		case TokenKind::String: return makeExpression(ExpressionKind::Path, token.location, token.text);
		case TokenKind::Name: return makeExpression(ExpressionKind::Name, token.location, token.text);
		default: break;
	}

	if (isSymbol(token, "(")) {
		return parseGroup(parser);
	}
	if (isSymbol(token, "[")) {
		return parseList(parser, token.location);
	}
	if (isSymbol(token, "{")) {
		return parseRecord(parser, token.location);
	}
	fail(token.location, "expected a value");
	return makeExpression(ExpressionKind::Number, token.location, "");
}

static Expression parseIndex(Parser& parser, Expression target) {
	Expression index = makeExpression(ExpressionKind::Index, target.location, "");
	index.items.push_back(std::move(target));
	index.items.push_back(parseExpression(parser));
	expect(parser, "]");
	return index;
}

static Expression parseMember(Parser& parser, Expression target) {
	Expression member = makeExpression(ExpressionKind::Member, target.location, expectName(parser));
	member.items.push_back(std::move(target));
	return member;
}

static Expression parsePostfix(Parser& parser) {
	Expression expression = parsePrimary(parser);
	while (true) {
		if (expression.kind == ExpressionKind::Name && accept(parser, "(")) {
			expression.kind     = ExpressionKind::Call;
			expression.builtin  = builtinOf(expression.text);
			expression.modifier = ModifierWord(wordValue(expression.text, WordRole::Modifier));
			expression.effect   = EffectWord(wordValue(expression.text, WordRole::Effect));
			expression.mask     = MaskWord(wordValue(expression.text, WordRole::Mask));
			parseArguments(parser, expression);
			continue;
		}
		if (accept(parser, "[")) {
			expression = parseIndex(parser, std::move(expression));
			continue;
		}
		if (accept(parser, ".")) {
			expression = parseMember(parser, std::move(expression));
			continue;
		}
		return expression;
	}
}

static Expression parseUnary(Parser& parser) {
	const Token& token = peekToken(parser, 0);
	if (!isSymbol(token, "-") && !isSymbol(token, "!")) {
		return parsePostfix(parser);
	}
	parser.at += 1;
	Expression unary = makeExpression(ExpressionKind::Unary, token.location, token.text);
	unary.items.push_back(parseUnary(parser));
	return unary;
}

static const std::vector<std::vector<std::string>>& binaryLevels() {
	static const std::vector<std::vector<std::string>> levels = {
		{ "||" },
		{ "&&" },
		{ "==", "!=", "<", "<=", ">", ">=" },
		{ "+", "-" },
		{ "*", "/" },
	};

	return levels;
}

static bool isLevelOperator(const Token& token, std::size_t level) {
	const std::vector<std::string>& symbols = binaryLevels()[level];
	return token.kind == TokenKind::Symbol && std::find(symbols.begin(), symbols.end(), token.text) != symbols.end();
}

static Expression parseLevel(Parser& parser, std::size_t level) {
	if (level == binaryLevels().size()) {
		return parseUnary(parser);
	}
	Expression left = parseLevel(parser, level + 1);
	while (isLevelOperator(peekToken(parser, 0), level)) {
		const Token& token = takeToken(parser);
		Expression binary  = makeExpression(ExpressionKind::Binary, token.location, token.text);
		binary.items.push_back(std::move(left));
		binary.items.push_back(parseLevel(parser, level + 1));
		left = std::move(binary);
	}
	return left;
}

static Expression parseExpression(Parser& parser) {
	return parseLevel(parser, 0);
}

static Statement makeStatement(StatementKind kind, const Location& location, const std::string& text) {
	return Statement {
		.kind        = kind,
		.location    = location,
		.text        = text,
		.word        = {},
		.join        = kind == StatementKind::Join ? JoinWord(wordValue(text, WordRole::Join)) : JoinWord::None,
		.setting     = kind == StatementKind::Setting ? SettingWord(wordValue(text, WordRole::Setting)) : SettingWord::None,
		.names       = {},
		.expressions = {},
		.body        = {},
	};
}

static std::vector<Statement> parseBlock(Parser& parser);
static Statement parseStatement(Parser& parser);

static Statement parseImport(Parser& parser, const Location& location) {
	const Token& path = takeToken(parser);
	if (path.kind != TokenKind::String) {
		fail(path.location, "expected a path in quotes");
	}
	expect(parser, ";");
	return makeStatement(StatementKind::Import, location, path.text);
}

static Statement parseLet(Parser& parser, const Location& location) {
	Statement let = makeStatement(StatementKind::Let, location, expectName(parser));
	expect(parser, "=");
	let.expressions = { parseExpression(parser) };
	expect(parser, ";");
	return let;
}

static Expression parseLoopSource(Parser& parser) {
	const Expression from   = parseExpression(parser);
	const Location location = peekToken(parser, 0).location;
	if (!accept(parser, "..")) {
		return from;
	}
	Expression range = makeExpression(ExpressionKind::Binary, location, "..");
	range.items      = { from, parseExpression(parser) };
	return range;
}

static Statement parseFor(Parser& parser, const Location& location) {
	Statement loop = makeStatement(StatementKind::For, location, "");
	do {
		loop.names.push_back(expectName(parser));
		expectWord(parser, "in");
		loop.expressions.push_back(parseLoopSource(parser));
	} while (accept(parser, ","));
	loop.body = parseBlock(parser);
	return loop;
}

static Statement parseIf(Parser& parser, const Location& location) {
	Statement branch   = makeStatement(StatementKind::If, location, "");
	branch.expressions = { parseExpression(parser) };
	branch.body        = parseBlock(parser);
	return branch;
}

static Statement parseReturn(Parser& parser, const Location& location) {
	Statement result = makeStatement(StatementKind::Return, location, "");
	if (accept(parser, ";")) {
		return result;
	}
	result.expressions = { parseExpression(parser) };
	expect(parser, ";");
	return result;
}

static std::vector<std::string> parseParameters(Parser& parser) {
	std::vector<std::string> names;
	expect(parser, "(");
	if (accept(parser, ")")) {
		return names;
	}
	do {
		names.push_back(expectName(parser));
	} while (continues(parser, ")"));
	return names;
}

static Statement parseDefinition(Parser& parser, StatementKind kind, const Location& location) {
	Statement definition = makeStatement(kind, location, expectName(parser));
	definition.names     = parseParameters(parser);
	definition.body      = parseBlock(parser);
	return definition;
}

static void parseField(Parser& parser, Statement& setting) {
	setting.names.push_back(expectName(parser));
	expect(parser, "=");
	setting.expressions.push_back(parseExpression(parser));
	expect(parser, ";");
}

static Statement parseSetting(Parser& parser, const Location& location, const std::string& block) {
	Statement setting = makeStatement(StatementKind::Setting, location, block);
	if (setting.setting == SettingWord::Sky || setting.setting == SettingWord::Light) {
		setting.word = expectName(parser);
	}
	expect(parser, "{");
	while (!failed() && !accept(parser, "}")) {
		parseField(parser, setting);
	}
	return setting;
}

static std::uint8_t tokenWord(const Token& token, WordRole role) {
	return token.kind == TokenKind::Name ? wordValue(token.text, role) : 0;
}

static bool isModifier(const Parser& parser) {
	return tokenWord(peekToken(parser, 0), WordRole::Modifier) != 0 && isSymbol(peekToken(parser, 1), "(");
}

static bool isSetting(const Parser& parser) {
	switch (SettingWord(tokenWord(peekToken(parser, 0), WordRole::Setting))) {
		case SettingWord::None: return false;
		case SettingWord::Clip: return isSymbol(peekToken(parser, 1), "{") && peekToken(parser, 2).kind == TokenKind::Name && isSymbol(peekToken(parser, 3), "=");
		case SettingWord::Sky:
		case SettingWord::Light: return isSymbol(peekToken(parser, 2), "{");
		default: return isSymbol(peekToken(parser, 1), "{");
	}
}

static std::vector<Expression> parseModifiers(Parser& parser) {
	std::vector<Expression> modifiers;
	while (isModifier(parser)) {
		modifiers.push_back(parsePostfix(parser));
	}
	return modifiers;
}

static void refuseReturns(const std::vector<Statement>& body) {
	for (const Statement& statement : body) {
		if (statement.kind == StatementKind::Return) {
			fail(statement.location, "return may not stand inside a join or a repeat");
			return;
		}
		refuseReturns(statement.body);
	}
}

static Statement parseJoin(Parser& parser, const Location& location) {
	Statement join = makeStatement(StatementKind::Join, location, expectName(parser));
	if (accept(parser, "(")) {
		join.expressions = { parseGroup(parser) };
	}
	join.body = parseBlock(parser);
	refuseReturns(join.body);
	return join;
}

static Statement parseRepeat(Parser& parser, const Location& location) {
	Statement repeat   = makeStatement(StatementKind::Join, location, "repeat");
	repeat.expressions = { parsePostfix(parser) };
	if (repeat.expressions[0].kind != ExpressionKind::Call) {
		fail(location, "repeat takes count and step");
	}
	repeat.body = parseBlock(parser);
	refuseReturns(repeat.body);
	return repeat;
}

static Statement parseTiles(Parser& parser, const Location& location) {
	Statement tiles   = makeStatement(StatementKind::Tiles, location, "tiles");
	tiles.expressions = { parsePostfix(parser) };
	if (tiles.expressions[0].kind != ExpressionKind::Call) {
		fail(location, "tiles take a step");
	}
	tiles.body = parseBlock(parser);
	return tiles;
}

static Statement parsePlace(Parser& parser, const Location& location, bool block) {
	Statement place   = makeStatement(StatementKind::Place, location, "");
	place.expressions = parseModifiers(parser);
	if (place.expressions.empty()) {
		fail(location, "expected at, turn, scale, paint, coat, rule or group");
	}
	if (block) {
		place.body = parseBlock(parser);
		return place;
	}
	if (isSymbol(peekToken(parser, 0), "{")) {
		fail(peekToken(parser, 0).location, "a block after modifiers needs 'with'");
	}
	place.body = { parseStatement(parser) };
	return place;
}

static Statement parseCall(Parser& parser, const Location& location) {
	if (isName(peekToken(parser, 0), "else")) {
		fail(location, "there is no else");
	}
	Statement call   = makeStatement(StatementKind::Call, location, "");
	call.expressions = { parseExpression(parser) };
	if (call.expressions[0].kind != ExpressionKind::Call) {
		fail(location, "a statement must call something");
	}
	expect(parser, ";");
	return call;
}

static StatementKind definitionKind(Keyword keyword) {
	if (keyword == Keyword::Surface) {
		return StatementKind::Surface;
	}
	return keyword == Keyword::Shape ? StatementKind::Shape : StatementKind::Function;
}

static std::optional<Statement> parseKeyword(Parser& parser) {
	const Token& token      = peekToken(parser, 0);
	const Location location = token.location;
	const Keyword keyword   = Keyword(tokenWord(token, WordRole::Keyword));
	if (keyword == Keyword::None) {
		return std::nullopt;
	}
	parser.at += 1;
	switch (keyword) {
		case Keyword::Import: return parseImport(parser, location);
		case Keyword::Let: return parseLet(parser, location);
		case Keyword::For: return parseFor(parser, location);
		case Keyword::If: return parseIf(parser, location);
		case Keyword::Return: return parseReturn(parser, location);
		case Keyword::With: return parsePlace(parser, location, true);
		default: return parseDefinition(parser, definitionKind(keyword), location);
	}
}

static Statement parseStatement(Parser& parser) {
	if (std::optional<Statement> keyword = parseKeyword(parser)) {
		return std::move(*keyword);
	}
	const Token& token = peekToken(parser, 0);
	if (isSetting(parser)) {
		parser.at += 1;
		return parseSetting(parser, token.location, token.text);
	}
	if (isModifier(parser)) {
		return parsePlace(parser, token.location, false);
	}
	const JoinWord join = JoinWord(tokenWord(token, WordRole::Join));
	if (join == JoinWord::Repeat) {
		return parseRepeat(parser, token.location);
	}
	if (join != JoinWord::None) {
		return parseJoin(parser, token.location);
	}
	if (isName(token, "tiles") && isSymbol(peekToken(parser, 1), "(")) {
		return parseTiles(parser, token.location);
	}
	return parseCall(parser, token.location);
}

static bool returnsValue(const Statement& statement) {
	return statement.kind == StatementKind::Return && !statement.expressions.empty();
}

static std::vector<Statement> parseBlock(Parser& parser) {
	expect(parser, "{");
	std::vector<Statement> body;
	while (!accept(parser, "}")) {
		if (peekToken(parser, 0).kind == TokenKind::End) {
			fail(peekToken(parser, 0).location, "block never ends");
			return body;
		}
		if (!body.empty() && returnsValue(body.back())) {
			fail(peekToken(parser, 0).location, "nothing may follow a return");
			return body;
		}
		body.push_back(parseStatement(parser));
	}
	return body;
}

static std::vector<Statement> parseFile(const std::vector<Token>& tokens) {
	Parser parser = {
		.tokens = tokens,
		.at     = 0,
	};

	std::vector<Statement> statements;
	while (peekToken(parser, 0).kind != TokenKind::End) {
		statements.push_back(parseStatement(parser));
	}
	return statements;
}

std::vector<Statement> parseSource(const std::string& text, const std::string* file) {
	const std::vector<Token> tokens = tokenize(text, file);
	if (failed()) {
		return {};
	}
	return parseFile(tokens);
}

}
