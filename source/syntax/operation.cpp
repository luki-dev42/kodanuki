#include "syntax/operation.h"

#include "sdf/numbers.h"
#include "syntax/compile.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

double fold(Opcode opcode, const Numbers& n) {
	switch (opcode) {
		case Opcode::Add: return n.a + n.b;
		case Opcode::Subtract: return n.a - n.b;
		case Opcode::Multiply: return n.a * n.b;
		case Opcode::Divide: return n.a / n.b;
		case Opcode::Negate: return -n.a;
		case Opcode::SquareRoot: return math::sqrt(n.a);
		case Opcode::Absolute: return math::abs(n.a);
		case Opcode::Floor: return math::floor(n.a);
		case Opcode::Sine: return math::sin(n.a);
		case Opcode::Cosine: return math::cos(n.a);
		case Opcode::Sign: return math::sign(n.a);
		case Opcode::ArcTangent: return math::atan2(n.a, n.b);
		case Opcode::Power: return math::pow(n.a, n.b);
		case Opcode::Minimum: return math::min(n.a, n.b);
		case Opcode::Maximum: return math::max(n.a, n.b);
		case Opcode::Less: return math::compare(math::Compare::Less, n.a, n.b);
		case Opcode::LessEqual: return math::compare(math::Compare::LessEqual, n.a, n.b);
		case Opcode::Equal: return math::compare(math::Compare::Equal, n.a, n.b);
		case Opcode::NotEqual: return math::compare(math::Compare::NotEqual, n.a, n.b);
		case Opcode::And: return math::compare(math::Compare::And, n.a, n.b);
		case Opcode::Or: return math::compare(math::Compare::Or, n.a, n.b);
		case Opcode::Not: return math::compare(math::Compare::Equal, n.a, 0);
		case Opcode::Select: return math::choose(n.a, n.b, n.c);
		default: return 0;
	}
}

static Value applyScalar(Evaluator& evaluator, const Operation& operation) {
	if (isKnown(operation.a) && isKnown(operation.b) && isKnown(operation.c)) {
		const Numbers operands = {
			.a = operation.a.number,
			.b = operation.b.number,
			.c = operation.c.number,
		};

		return numberValue(fold(operation.opcode, operands));
	}
	expectNumber(operation.a, operation.location);
	expectNumber(operation.b, operation.location);
	expectNumber(operation.c, operation.location);
	if (failed()) {
		return numberValue(0);
	}
	return emitOperation(evaluator, operation);
}

static bool hasList(const Operation& operation) {
	return operation.a.kind == ValueKind::List || operation.b.kind == ValueKind::List || operation.c.kind == ValueKind::List;
}

static std::size_t broadcastSize(const Operation& operation) {
	std::size_t size = 0;
	for (const Value* value : { &operation.a, &operation.b, &operation.c }) {
		if (value->kind != ValueKind::List) {
			continue;
		}
		if (size != 0 && size != value->items.size()) {
			fail(operation.location, "lists of different lengths");
			return 0;
		}
		size = value->items.size();
	}
	return size;
}

static const Value& itemOrSelf(const Value& value, std::size_t index) {
	return value.kind == ValueKind::List ? value.items[index] : value;
}

static Operation itemOperation(const Operation& operation, std::size_t i) {
	return Operation {
		.opcode   = operation.opcode,
		.a        = itemOrSelf(operation.a, i),
		.b        = itemOrSelf(operation.b, i),
		.c        = itemOrSelf(operation.c, i),
		.location = operation.location,
	};
}

static Value apply(Evaluator& evaluator, const Operation& operation) {
	if (!hasList(operation)) {
		return applyScalar(evaluator, operation);
	}
	std::vector<Value> items;
	const std::size_t size = broadcastSize(operation);
	items.reserve(size);
	for (std::size_t i = 0; i < size; ++i) {
		items.push_back(apply(evaluator, itemOperation(operation, i)));
	}
	return listValue(std::move(items));
}

Value applied(Evaluator& evaluator, Opcode opcode, const Value& a, const Value& b, const Location& location) {
	const Operation operation = {
		.opcode   = opcode,
		.a        = a,
		.b        = b,
		.c        = zeroValue(),
		.location = location,
	};

	return apply(evaluator, operation);
}

static Value foldList(Evaluator& evaluator, const Operation& operation) {
	if (operation.a.kind != ValueKind::List || operation.a.items.empty()) {
		return operation.a;
	}
	Value total = operation.a.items[0];
	for (std::size_t i = 1; i < operation.a.items.size(); ++i) {
		total = applied(evaluator, operation.opcode, total, operation.a.items[i], operation.location);
	}
	return total;
}

static Value dotValue(Evaluator& evaluator, const Operation& operation) {
	const Value products = applied(evaluator, Opcode::Multiply, operation.a, operation.b, operation.location);

	const Operation sum = {
		.opcode   = Opcode::Add,
		.a        = products,
		.b        = zeroValue(),
		.c        = zeroValue(),
		.location = operation.location,
	};

	return foldList(evaluator, sum);
}

static Value lengthValue(Evaluator& evaluator, const Value& a, const Location& location) {
	if (a.kind != ValueKind::List) {
		return applied(evaluator, Opcode::Absolute, a, zeroValue(), location);
	}

	const Operation operands = {
		.opcode   = Opcode::Multiply,
		.a        = a,
		.b        = a,
		.c        = zeroValue(),
		.location = location,
	};

	const Value squared = dotValue(evaluator, operands);

	return applied(evaluator, Opcode::SquareRoot, squared, zeroValue(), location);
}

static Value crossItem(Evaluator& evaluator, const Operation& operation, std::size_t i) {
	const std::size_t j = (i + 1) % 3;
	const std::size_t k = (i + 2) % 3;

	const Value aj    = listItem(operation.a, j, operation.location);
	const Value bk    = listItem(operation.b, k, operation.location);
	const Value left  = applied(evaluator, Opcode::Multiply, aj, bk, operation.location);
	const Value ak    = listItem(operation.a, k, operation.location);
	const Value bj    = listItem(operation.b, j, operation.location);
	const Value right = applied(evaluator, Opcode::Multiply, ak, bj, operation.location);
	return applied(evaluator, Opcode::Subtract, left, right, operation.location);
}

static Value crossValue(Evaluator& evaluator, const Operation& operation) {
	return listValue({ crossItem(evaluator, operation, 0), crossItem(evaluator, operation, 1), crossItem(evaluator, operation, 2) });
}

Operation operationOf(const Call& call, Opcode opcode, std::size_t count) {
	expectCount(call, count);
	const Value& zero = zeroValue();
	if (failed()) {
		return Operation {
			.opcode   = opcode,
			.a        = zero,
			.b        = zero,
			.c        = zero,
			.location = call.expression.location,
		};
	}
	return Operation {
		.opcode   = opcode,
		.a        = call.arguments.positional[0],
		.b        = count > 1 ? call.arguments.positional[1] : zero,
		.c        = count > 2 ? call.arguments.positional[2] : zero,
		.location = call.expression.location,
	};
}

static const Value* unpickable(const Value& value) {
	if (value.kind == ValueKind::Number) {
		return nullptr;
	}
	if (value.kind != ValueKind::List) {
		return &value;
	}
	for (const Value& item : value.items) {
		if (const Value* found = unpickable(item)) {
			return found;
		}
	}
	return nullptr;
}

static void expectPickable(const Value& value, const Location& location) {
	if (const Value* found = unpickable(value); found && found->kind != ValueKind::Word) {
		fail(location, std::string("select picks ") + kindName(found->kind) + " only by a condition known when the scene loads");
	}
}

Value selectValue(Evaluator& evaluator, const Operation& operation) {
	if (isKnown(operation.a)) {
		return operation.a.number != 0 ? operation.b : operation.c;
	}

	const Operation selection = {
		.opcode   = Opcode::Select,
		.a        = operation.a,
		.b        = operation.b,
		.c        = operation.c,
		.location = operation.location,
	};

	return apply(evaluator, selection);
}

static Value pickedValue(Evaluator& evaluator, const Operation& operation) {
	if (!isKnown(operation.a)) {
		expectPickable(operation.b, operation.location);
		expectPickable(operation.c, operation.location);
	}
	return selectValue(evaluator, operation);
}

static Value clampValue(Evaluator& evaluator, const Operation& operation) {
	const Value low = applied(evaluator, Opcode::Maximum, operation.a, operation.b, operation.location);
	return applied(evaluator, Opcode::Minimum, low, operation.c, operation.location);
}

static Value mixValue(Evaluator& evaluator, const Operation& operation) {
	const Value span = applied(evaluator, Opcode::Subtract, operation.b, operation.a, operation.location);
	const Value step = applied(evaluator, Opcode::Multiply, span, operation.c, operation.location);
	return applied(evaluator, Opcode::Add, operation.a, step, operation.location);
}

static Value normalizeValue(Evaluator& evaluator, const Operation& operation) {
	const Value length = lengthValue(evaluator, operation.a, operation.location);
	return applied(evaluator, Opcode::Divide, operation.a, length, operation.location);
}

static Value countValue(const Operation& operation) {
	if (operation.a.kind != ValueKind::List) {
		fail(operation.location, "count takes a list");
		return numberValue(0);
	}
	return numberValue(double(operation.a.items.size()));
}

static BuiltinStep builtinStepOf(Opcode opcode, std::size_t count, bool numeric) {
	return BuiltinStep {
		.opcode  = opcode,
		.count   = count,
		.numeric = numeric,
	};
}

BuiltinStep builtinStep(Builtin builtin) {
	switch (builtin) {
		case Builtin::SquareRoot: return builtinStepOf(Opcode::SquareRoot, 1, true);
		case Builtin::Absolute: return builtinStepOf(Opcode::Absolute, 1, true);
		case Builtin::Floor: return builtinStepOf(Opcode::Floor, 1, true);
		case Builtin::Sine: return builtinStepOf(Opcode::Sine, 1, true);
		case Builtin::Cosine: return builtinStepOf(Opcode::Cosine, 1, true);
		case Builtin::Sign: return builtinStepOf(Opcode::Sign, 1, true);
		case Builtin::ArcTangent: return builtinStepOf(Opcode::ArcTangent, 2, true);
		case Builtin::Power: return builtinStepOf(Opcode::Power, 2, true);
		case Builtin::Minimum: return builtinStepOf(Opcode::Minimum, 2, true);
		case Builtin::Maximum: return builtinStepOf(Opcode::Maximum, 2, true);
		case Builtin::Clamp: return builtinStepOf(Opcode::Add, 3, true);
		case Builtin::Mix: return builtinStepOf(Opcode::Add, 3, true);
		case Builtin::Select: return builtinStepOf(Opcode::Select, 3, true);
		case Builtin::Dot: return builtinStepOf(Opcode::Add, 2, false);
		case Builtin::Cross: return builtinStepOf(Opcode::Add, 2, false);
		case Builtin::Length: return builtinStepOf(Opcode::Add, 1, false);
		case Builtin::Normalize: return builtinStepOf(Opcode::Add, 1, false);
		case Builtin::All: return builtinStepOf(Opcode::And, 1, false);
		case Builtin::Any: return builtinStepOf(Opcode::Or, 1, false);
		case Builtin::Count: return builtinStepOf(Opcode::Add, 1, false);
		default: return builtinStepOf(Opcode::Constant, 0, false);
	}
}

Value operationValue(Evaluator& evaluator, Builtin builtin, const Operation& operation) {
	switch (builtin) {
		case Builtin::Clamp: return clampValue(evaluator, operation);
		case Builtin::Mix: return mixValue(evaluator, operation);
		case Builtin::Select: return pickedValue(evaluator, operation);
		case Builtin::Dot: return dotValue(evaluator, operation);
		case Builtin::Cross: return crossValue(evaluator, operation);
		case Builtin::Length: return lengthValue(evaluator, operation.a, operation.location);
		case Builtin::Normalize: return normalizeValue(evaluator, operation);
		case Builtin::All: return foldList(evaluator, operation);
		case Builtin::Any: return foldList(evaluator, operation);
		case Builtin::Count: return countValue(operation);
		default: return apply(evaluator, operation);
	}
}

bool numericCall(const Expression& call) {
	const BuiltinStep step = builtinStep(call.builtin);
	return step.numeric && call.items.size() == step.count && unnamedItems(call);
}

struct NumericArguments {
	std::optional<Value> held[3];
	const Value* values[3];
	double numbers[3];
};

static bool evaluateNumbers(Evaluator& evaluator, const Expression& call, NumericArguments& arguments) {
	bool known = true;
	for (std::size_t i = 0; i < call.items.size(); ++i) {
		std::optional<Value>& held = arguments.held[i];
		const Value* value         = evaluatedOperand(evaluator, call.items[i], held, arguments.numbers[i]);
		arguments.values[i]        = value && !heldIn(value, held) ? &held.emplace(*value) : value;
		known                      = known && !value;
	}
	return known;
}

Value numericCallValue(Evaluator& evaluator, const Expression& call) {
	NumericArguments numeric = {};
	if (evaluateNumbers(evaluator, call, numeric)) {
		const Value a = numberValue(numeric.numbers[0]);
		const Value b = numberValue(numeric.numbers[1]);
		const Value c = numberValue(numeric.numbers[2]);

		const Operation operation = {
			.opcode   = builtinStep(call.builtin).opcode,
			.a        = a,
			.b        = b,
			.c        = c,
			.location = call.location,
		};

		return operationValue(evaluator, call.builtin, operation);
	}
	Arguments arguments = {
		.positional = {},
		.named      = {},
	};

	for (std::size_t i = 0; i < call.items.size(); ++i) {
		arguments.positional.push_back(numeric.values[i] ? std::move(*numeric.held[i]) : numberValue(numeric.numbers[i]));
	}
	return builtinValue(evaluator, { .arguments = arguments, .expression = call });
}

}
