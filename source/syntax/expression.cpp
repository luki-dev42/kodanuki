#include "syntax/expression.h"

#include "syntax/builtins.h"
#include "syntax/evaluator.h"
#include "syntax/failure.h"
#include "syntax/looks.h"
#include "syntax/network.h"
#include "syntax/operation.h"
#include "syntax/parser.h"
#include "syntax/scope.h"
#include "syntax/statements.h"
#include "syntax/value.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

static Opcode binaryOpcode(const std::string& symbol) {
	switch (symbol[0]) {
		case '+': return Opcode::Add;
		case '-': return Opcode::Subtract;
		case '*': return Opcode::Multiply;
		case '/': return Opcode::Divide;
		case '<':
		case '>': return symbol.size() == 1 ? Opcode::Less : Opcode::LessEqual;
		case '=': return Opcode::Equal;
		case '!': return Opcode::NotEqual;
		case '&': return Opcode::And;
		default: return Opcode::Or;
	}
}

bool matchingRecords(const Value& first, const Value& item, const Location& location) {
	if (isRecord(item) != isRecord(first)) {
		fail(location, "a list that mixes records and other kinds");
		return false;
	}
	if (isRecord(item) && !sameFields(item, first)) {
		fail(location, "a list that mixes records of different fields");
		return false;
	}
	return true;
}

static void checkRecords(const std::vector<Value>& items, const Location& location) {
	if (std::none_of(items.begin(), items.end(), isRecord)) {
		return;
	}
	for (const Value& item : items) {
		if (!matchingRecords(items[0], item, location)) {
			return;
		}
	}
}

static Value checkedList(std::vector<Value> items, const Location& location) {
	checkRecords(items, location);
	return listValue(std::move(items));
}

static Value evaluateList(Evaluator& evaluator, const Expression& expression) {
	std::vector<Value> items;
	items.reserve(expression.items.size());
	for (const Expression& item : expression.items) {
		items.push_back(evaluateExpression(evaluator, item));
	}
	return checkedList(std::move(items), expression.location);
}

static Value evaluateRecord(Evaluator& evaluator, const Expression& expression) {
	std::vector<Value> items;
	items.reserve(expression.items.size());
	for (const Expression& item : expression.items) {
		items.push_back(evaluateExpression(evaluator, item));
	}
	return recordValue(expression.names, items);
}

static const Value* itemPlace(const Value* list, const Value& index) {
	if (!list || list->kind != ValueKind::List || !isKnown(index) || index.number < 0 || index.number != std::floor(index.number)) {
		return nullptr;
	}
	return index.number < double(list->items.size()) ? &list->items[std::size_t(index.number)] : nullptr;
}

static const Value* fieldPlace(const Value* record, const std::string& name) {
	if (!record || !isRecord(*record)) {
		return nullptr;
	}
	const std::vector<std::string>& fields = recordFields(*record);
	const auto found                       = std::find(fields.begin(), fields.end(), name);
	return found == fields.end() ? nullptr : &record->items[std::size_t(found - fields.begin())];
}

static const Value* placeOf(Evaluator& evaluator, const Expression& expression) {
	if (evaluator.compiler) {
		return nullptr;
	}
	if (expression.kind == ExpressionKind::Name) {
		return namedPlace(evaluator, expression.text);
	}
	if (expression.kind == ExpressionKind::Index) {
		const Value index = evaluateExpression(evaluator, expression.items[1]);
		return itemPlace(placeOf(evaluator, expression.items[0]), index);
	}
	if (expression.kind == ExpressionKind::Member) {
		return fieldPlace(placeOf(evaluator, expression.items[0]), expression.text);
	}
	return nullptr;
}

static Value memberOf(const Value& value, const Expression& member) {
	if (isRecord(value)) {
		return fieldOf(value, member.text, member.location);
	}
	return swizzle(value, member.text, member.location);
}

static Value compiledIndex(Evaluator& evaluator, const Expression& expression) {
	const Value list  = evaluateExpression(evaluator, expression.items[0]);
	const Value index = evaluateExpression(evaluator, expression.items[1]);
	return listItem(list, constantIndex(index, expression.items[1].location), expression.location);
}

static bool decidesAlone(double a, const std::string& symbol) {
	return (symbol[0] == '&' && a == 0) || (symbol[0] == '|' && a != 0);
}

static bool readsOnly(const Expression& expression) {
	return expression.kind == ExpressionKind::Number || expression.kind == ExpressionKind::Name;
}

bool heldIn(const Value* value, const std::optional<Value>& held) {
	return held && value == &*held;
}

static const Value* knownOrHeld(const Value& value, double& number) {
	if (!isKnown(value)) {
		return &value;
	}
	number = value.number;
	return nullptr;
}

static const Value* namedOperand(Evaluator& evaluator, const Expression& expression, std::optional<Value>& held, double& number) {
	if (const Value* found = namedPlace(evaluator, expression.text)) {
		return knownOrHeld(*found, number);
	}
	return knownOrHeld(held.emplace(unboundName(evaluator, expression)), number);
}

static const Value& operandOf(const Value* value, double number, std::optional<Value>& held) {
	return value ? *value : held.emplace(numberValue(number));
}

static const Value* unaryOperand(Evaluator& evaluator, const Expression& expression, std::optional<Value>& held, double& number) {
	std::optional<Value> heldA;
	double a            = 0;
	const Value* value  = evaluatedOperand(evaluator, expression.items[0], heldA, a);
	const Opcode opcode = expression.text == "-" ? Opcode::Negate : Opcode::Not;
	if (!value) {
		number = fold(opcode, { .a = a, .b = 0, .c = 0 });
		return nullptr;
	}
	return knownOrHeld(held.emplace(applied(evaluator, opcode, *value, zeroValue(), expression.location)), number);
}

static const Value* firstOperand(Evaluator& evaluator, const Expression& expression, std::optional<Value>& held, double& number) {
	const Value* value = evaluatedOperand(evaluator, expression.items[0], held, number);
	if (!value || readsOnly(expression.items[1]) || heldIn(value, held)) {
		return value;
	}
	return &held.emplace(*value);
}

struct Operands {
	const Value* a;
	double numberA;
	const Value* b;
	double numberB;
};

static const Value* combinedOperands(Evaluator& evaluator, const Expression& expression, const Operands& operands, std::optional<Value>& held, double& number) {
	const bool swapped = expression.text[0] == '>';
	if (!operands.a && !operands.b) {
		const Numbers ordered = {
			.a = swapped ? operands.numberB : operands.numberA,
			.b = swapped ? operands.numberA : operands.numberB,
			.c = 0,
		};

		number = fold(binaryOpcode(expression.text), ordered);
		return nullptr;
	}
	std::optional<Value> heldA;
	std::optional<Value> heldB;
	const Value& a = operandOf(operands.a, operands.numberA, heldA);
	const Value& b = operandOf(operands.b, operands.numberB, heldB);
	return knownOrHeld(held.emplace(applied(evaluator, binaryOpcode(expression.text), swapped ? b : a, swapped ? a : b, expression.location)), number);
}

static const Value* binaryOperand(Evaluator& evaluator, const Expression& expression, std::optional<Value>& held, double& number) {
	std::optional<Value> heldA;
	std::optional<Value> heldB;
	double a       = 0;
	double b       = 0;
	const Value* x = firstOperand(evaluator, expression, heldA, a);
	if (!x && decidesAlone(a, expression.text)) {
		number = a == 0 ? 0 : 1;
		return nullptr;
	}
	const Value* y = evaluatedOperand(evaluator, expression.items[1], heldB, b);
	if (expression.text[0] == '.') {
		fail(expression.location, "a range is only for 'for'");
		number = 0;
		return nullptr;
	}
	return combinedOperands(evaluator, expression, { .a = x, .numberA = a, .b = y, .numberB = b }, held, number);
}

static const Value* memberOperand(Evaluator& evaluator, const Expression& member, std::optional<Value>& held, double& number) {
	const Value* value = placeOf(evaluator, member.items[0]);
	if (const Value* field = fieldPlace(value, member.text)) {
		return knownOrHeld(*field, number);
	}
	if (value) {
		return knownOrHeld(held.emplace(memberOf(*value, member)), number);
	}
	return knownOrHeld(held.emplace(memberOf(evaluateExpression(evaluator, member.items[0]), member)), number);
}

static const Value* inRange(const Value* list, std::size_t index) {
	return list && list->kind == ValueKind::List && index < list->items.size() ? &list->items[index] : nullptr;
}

static const Value* indexOperand(Evaluator& evaluator, const Expression& expression, std::optional<Value>& held, double& number) {
	if (evaluator.compiler) {
		return knownOrHeld(held.emplace(compiledIndex(evaluator, expression)), number);
	}
	const Value index    = evaluateExpression(evaluator, expression.items[1]);
	const std::size_t at = failed() ? 0 : constantIndex(index, expression.items[1].location);
	const Value* list    = failed() ? nullptr : placeOf(evaluator, expression.items[0]);
	if (const Value* item = inRange(list, at)) {
		return knownOrHeld(*item, number);
	}
	if (list) {
		return knownOrHeld(held.emplace(listItem(*list, at, expression.location)), number);
	}
	return knownOrHeld(held.emplace(listItem(evaluateExpression(evaluator, expression.items[0]), at, expression.location)), number);
}

const Value* evaluatedOperand(Evaluator& evaluator, const Expression& expression, std::optional<Value>& held, double& number) {
	if (failed()) {
		number = 0;
		return nullptr;
	}
	switch (expression.kind) {
		case ExpressionKind::Number: number = expression.number; return nullptr;
		case ExpressionKind::Name: return namedOperand(evaluator, expression, held, number);
		case ExpressionKind::Unary: return unaryOperand(evaluator, expression, held, number);
		case ExpressionKind::Binary: return binaryOperand(evaluator, expression, held, number);
		case ExpressionKind::Member: return memberOperand(evaluator, expression, held, number);
		case ExpressionKind::Index: return indexOperand(evaluator, expression, held, number);
		default: return knownOrHeld(held.emplace(evaluateExpression(evaluator, expression)), number);
	}
}

static Value evaluateOperation(Evaluator& evaluator, const Expression& expression) {
	std::optional<Value> held;
	double number      = 0;
	const Value* value = evaluatedOperand(evaluator, expression, held, number);
	if (!value) {
		return numberValue(number);
	}
	return heldIn(value, held) ? std::move(*held) : *value;
}

static Value evaluateCall(Evaluator& evaluator, const Expression& expression);

static Value evaluateComprehension(Evaluator& evaluator, const Expression& comprehension);

static Value pathValue(const Expression& expression) {
	Value word = valueOfKind(ValueKind::Word);
	word.word  = &expression.text;
	return word;
}

Value evaluateExpression(Evaluator& evaluator, const Expression& expression) {
	if (failed()) {
		return numberValue(0);
	}
	switch (expression.kind) {
		case ExpressionKind::Number: return numberValue(expression.number);
		case ExpressionKind::Colour: return colourValue(expression.text);
		case ExpressionKind::Path: return pathValue(expression);
		case ExpressionKind::Name: return lookup(evaluator, expression);
		case ExpressionKind::List: return evaluateList(evaluator, expression);
		case ExpressionKind::Call: return evaluateCall(evaluator, expression);
		case ExpressionKind::Index: return evaluateOperation(evaluator, expression);
		case ExpressionKind::Member: return evaluateOperation(evaluator, expression);
		case ExpressionKind::Unary: return evaluateOperation(evaluator, expression);
		case ExpressionKind::Binary: return evaluateOperation(evaluator, expression);
		case ExpressionKind::Comprehension: return evaluateComprehension(evaluator, expression);
		case ExpressionKind::Record: return evaluateRecord(evaluator, expression);
	}

	return numberValue(0);
}

Arguments evaluateArguments(Evaluator& evaluator, const Expression& call) {
	Arguments arguments = {
		.positional = {},
		.named      = {},
	};

	arguments.positional.reserve(call.items.size());
	for (std::size_t i = 0; i < call.items.size(); ++i) {
		Value value = evaluateExpression(evaluator, call.items[i]);
		if (call.names[i].empty()) {
			arguments.positional.push_back(std::move(value));
			continue;
		}
		arguments.named[call.names[i]] = std::move(value);
	}
	return arguments;
}

Value positional(const Call& call, std::size_t index) {
	if (index >= call.arguments.positional.size()) {
		fail(call.expression.location, call.expression.text + " needs " + std::to_string(index + 1) + " arguments");
		return numberValue(0);
	}
	return call.arguments.positional[index];
}

void expectCount(const Call& call, std::size_t count) {
	if (call.arguments.positional.size() != count || !call.arguments.named.empty()) {
		fail(call.expression.location, call.expression.text + " takes " + std::to_string(count) + " arguments");
	}
}

static void bindParameters(Evaluator& evaluator, const Invocation& call, std::vector<Value> arguments) {
	const Statement& definition = call.definition;
	if (arguments.size() != definition.names.size()) {
		fail(call.location, definition.text + " takes " + std::to_string(definition.names.size()) + " arguments");
		return;
	}
	for (std::size_t i = 0; i < arguments.size(); ++i) {
		bindLocal(evaluator, definition.names[i], std::move(arguments[i]));
	}
}

void runDefinition(Evaluator& evaluator, const Invocation& call, std::vector<Value> arguments) {
	const std::size_t savedBase = evaluator.base;
	const bool savedIsolated    = evaluator.isolated;
	evaluator.base              = evaluator.blocks.size();
	evaluator.isolated          = call.definition.kind == StatementKind::Function;
	openBlock(evaluator);
	bindParameters(evaluator, call, std::move(arguments));
	runBlock(evaluator, call.definition.body, call.context);
	closeBlock(evaluator);
	evaluator.base     = savedBase;
	evaluator.isolated = savedIsolated;
}

Value inlineFunction(Evaluator& evaluator, const Invocation& call, std::vector<Value> arguments) {
	const bool savedReturned = evaluator.returned;
	evaluator.returned       = false;
	runDefinition(evaluator, call, std::move(arguments));
	if (!evaluator.returned) {
		fail(call.definition.location, call.definition.text + " never returns");
	}
	evaluator.returned = savedReturned;
	return std::move(evaluator.result);
}

static bool isComputed(const Statement& definition) {
	return definition.kind == StatementKind::Surface || definition.kind == StatementKind::Function;
}

static const Statement* findFunction(const Evaluator& evaluator, const Expression& call) {
	const auto found = evaluator.definitions.find(call.text);
	if (found == evaluator.definitions.end() || !isComputed(*found->second)) {
		fail(call.location, "unknown function '" + call.text + "'");
		return nullptr;
	}
	return found->second;
}

static Value callFunction(Evaluator& evaluator, const Expression& call, Arguments arguments) {
	const Statement* found = findFunction(evaluator, call);
	if (!found) {
		return numberValue(0);
	}
	const Statement& function = *found;
	if (!arguments.named.empty()) {
		fail(call.location, function.text + " takes positional arguments");
		return numberValue(0);
	}
	if (evaluator.compiler || function.kind == StatementKind::Function) {
		const Invocation invocation = {
			.definition = function,
			.context    = rootContext(),
			.location   = call.location,
		};

		return inlineFunction(evaluator, invocation, std::move(arguments.positional));
	}

	const Pattern pattern = {
		.function  = &function,
		.arguments = std::move(arguments.positional),
		.location  = call.location,
		.world     = false,
		.stops     = {},
	};

	return patternValue(pattern);
}

static Value printedValue(const Call& call) {
	fail(call.expression.location, "print stands alone as a statement");
	return numberValue(0);
}

static Value builtinOperation(Evaluator& evaluator, const Call& call) {
	const BuiltinStep step = builtinStep(call.expression.builtin);
	return operationValue(evaluator, call.expression.builtin, operationOf(call, step.opcode, step.count));
}

Value builtinValue(Evaluator& evaluator, const Call& call) {
	switch (call.expression.builtin) {
		case Builtin::SquareRoot:
		case Builtin::Absolute:
		case Builtin::Floor:
		case Builtin::Sine:
		case Builtin::Cosine:
		case Builtin::Sign:
		case Builtin::ArcTangent:
		case Builtin::Power:
		case Builtin::Minimum:
		case Builtin::Maximum:
		case Builtin::Clamp:
		case Builtin::Mix:
		case Builtin::Select:
		case Builtin::Dot:
		case Builtin::Cross:
		case Builtin::Length:
		case Builtin::Normalize:
		case Builtin::All:
		case Builtin::Any:
		case Builtin::Count: return builtinOperation(evaluator, call);
		case Builtin::Append: return grownCall(call);
		case Builtin::Join: return grownCall(call);
		case Builtin::Linear: return stopsValue(evaluator, call, false);
		case Builtin::Smooth: return stopsValue(evaluator, call, true);
		case Builtin::Hash: return hashValue(call);
		case Builtin::Noise: return noiseValue(call);
		case Builtin::FractalNoise: return fbmValue(call);
		case Builtin::Eye: return eyeValue(evaluator, call);
		case Builtin::EyeBand: return bandValue(evaluator, call);
		case Builtin::Network: return madeNetwork(call);
		case Builtin::Nearest: return nearestCall(call);
		case Builtin::Within: return withinCall(call);
		case Builtin::Matte: return madeMaterial(evaluator, call);
		case Builtin::Plastic: return madeMaterial(evaluator, call);
		case Builtin::Metal: return madeMaterial(evaluator, call);
		case Builtin::Glass: return madeMaterial(evaluator, call);
		case Builtin::Portal: return madePortal(evaluator, call);
		case Builtin::World: return worldPattern(call);
		case Builtin::Ramp: return rampPattern(call);
		case Builtin::Print: return printedValue(call);
		case Builtin::None: break;
	}

	return numberValue(0);
}

static const Value* countedPlace(Evaluator& evaluator, const Expression& call) {
	if (call.builtin != Builtin::Count || call.items.size() != 1 || !call.names[0].empty()) {
		return nullptr;
	}
	const Value* list = placeOf(evaluator, call.items[0]);
	return list && list->kind == ValueKind::List ? list : nullptr;
}

static Value evaluateCall(Evaluator& evaluator, const Expression& expression) {
	if (expression.modifier == ModifierWord::Coat) {
		return coatValue(evaluator, expression);
	}
	if (const Value* list = countedPlace(evaluator, expression)) {
		return numberValue(double(list->items.size()));
	}
	if (numericCall(expression)) {
		return numericCallValue(evaluator, expression);
	}
	Arguments arguments = evaluateArguments(evaluator, expression);
	if (expression.builtin == Builtin::None) {
		return callFunction(evaluator, expression, std::move(arguments));
	}

	const Call call = {
		.arguments  = arguments,
		.expression = expression,
	};

	return builtinValue(evaluator, call);
}

std::string unknownName(const std::map<std::string, Value>& given, const std::vector<std::string>& known) {
	for (const auto& [name, value] : given) {
		if (std::find(known.begin(), known.end(), name) == known.end()) {
			return name;
		}
	}
	return {};
}

bool unnamedItems(const Expression& modifier) {
	return std::all_of(modifier.names.begin(), modifier.names.end(), [](const std::string& name) {
		return name.empty();
	});
}

static std::vector<Value> rangeValues(Evaluator& evaluator, const Expression& range) {
	const Value from = evaluateExpression(evaluator, range.items[0]);
	const Value to   = evaluateExpression(evaluator, range.items[1]);
	if (!isKnown(from) || !isKnown(to)) {
		fail(range.location, "a loop's bounds must be known when the scene loads");
		return {};
	}
	std::vector<Value> values;
	for (double i = from.number; i < to.number; i += 1) {
		values.push_back(numberValue(i));
	}
	return values;
}

std::vector<Value> loopValues(Evaluator& evaluator, const Expression& source) {
	if (source.kind == ExpressionKind::Binary && source.text == "..") {
		return rangeValues(evaluator, source);
	}
	Value list = evaluateExpression(evaluator, source);
	if (list.kind != ValueKind::List) {
		fail(source.location, "a loop runs over a range or a list");
		return {};
	}
	return std::move(list.items);
}

struct ComprehensionLevel {
	const Expression& comprehension;
	std::size_t level;
};

static bool kept(Evaluator& evaluator, const Expression& comprehension) {
	if (comprehension.text != "if") {
		return true;
	}
	const Value condition = evaluateExpression(evaluator, comprehension.items.back());
	if (condition.kind != ValueKind::Number || !isKnown(condition)) {
		fail(comprehension.items.back().location, "a comprehension's condition must be known when the scene loads");
		return false;
	}
	return condition.number != 0;
}

static std::vector<Value> comprehendLevel(Evaluator& evaluator, const ComprehensionLevel& at);

static std::vector<Value> innerElements(Evaluator& evaluator, const ComprehensionLevel& at) {
	if (at.level + 1 < at.comprehension.names.size()) {
		const ComprehensionLevel next = {
			.comprehension = at.comprehension,
			.level         = at.level + 1,
		};

		return comprehendLevel(evaluator, next);
	}
	if (!kept(evaluator, at.comprehension)) {
		return {};
	}
	std::vector<Value> element;
	element.push_back(evaluateExpression(evaluator, at.comprehension.items[0]));
	return element;
}

static std::vector<Value> comprehendLevel(Evaluator& evaluator, const ComprehensionLevel& at) {
	std::vector<Value> elements;
	for (Value& value : loopValues(evaluator, at.comprehension.items[at.level + 1])) {
		openBlock(evaluator);
		bindLocal(evaluator, at.comprehension.names[at.level], std::move(value));
		std::vector<Value> inner = innerElements(evaluator, at);
		closeBlock(evaluator);
		elements.insert(elements.end(), std::make_move_iterator(inner.begin()), std::make_move_iterator(inner.end()));
	}
	return elements;
}

static Value evaluateComprehension(Evaluator& evaluator, const Expression& comprehension) {
	const ComprehensionLevel first = {
		.comprehension = comprehension,
		.level         = 0,
	};

	return checkedList(comprehendLevel(evaluator, first), comprehension.location);
}

}
