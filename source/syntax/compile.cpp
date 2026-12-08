#include "syntax/compile.h"

#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/operation.h"
#include "syntax/scope.h"
#include "syntax/value.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

static Value slotValue(std::uint32_t slot) {
	Value value = valueOfKind(ValueKind::Number);
	value.slot  = std::int32_t(slot);
	return value;
}

static std::uint32_t pushStep(Compiler& compiler, const Step& step) {
	compiler.program.steps.push_back(step);
	return std::uint32_t(compiler.program.steps.size() - 1);
}

static std::uint32_t constantSlot(Compiler& compiler, double number) {
	const auto found = compiler.constants.find(number);
	if (found != compiler.constants.end()) {
		return found->second;
	}

	const Step constant = {
		.opcode = Opcode::Constant,
		.a      = 0,
		.b      = 0,
		.c      = 0,
		.value  = number,
		.leaf   = noLeaf,
	};

	const std::uint32_t slot = pushStep(compiler, constant);

	compiler.constants[number] = slot;
	return slot;
}

std::uint32_t slotOf(Evaluator& evaluator, const Value& value) {
	if (value.slot >= 0) {
		return std::uint32_t(value.slot);
	}
	return constantSlot(*evaluator.compiler, value.number);
}

Value emitOperation(Evaluator& evaluator, const Operation& operation) {
	const std::uint32_t a = slotOf(evaluator, operation.a);
	const std::uint32_t b = slotOf(evaluator, operation.b);
	const std::uint32_t c = slotOf(evaluator, operation.c);

	const Step step = {
		.opcode = operation.opcode,
		.a      = std::uint16_t(a),
		.b      = std::uint16_t(b),
		.c      = std::uint16_t(c),
		.value  = 0,
		.leaf   = noLeaf,
	};

	return slotValue(pushStep(*evaluator.compiler, step));
}

static bool isRuntime(const Value& value) {
	if (value.kind == ValueKind::Number) {
		return true;
	}
	if (value.kind != ValueKind::List && value.kind != ValueKind::Record) {
		return false;
	}
	return std::all_of(value.items.begin(), value.items.end(), isRuntime);
}

static bool holdsKind(const Value& value, ValueKind kind) {
	return value.kind == kind || std::any_of(value.items.begin(), value.items.end(), [&](const Value& item) {
			   return holdsKind(item, kind);
		   });
}

static bool anyHolds(const std::vector<Value>& values, ValueKind kind) {
	return std::any_of(values.begin(), values.end(), [&](const Value& value) {
		return holdsKind(value, kind);
	});
}

static bool unpassable(const Value& argument) {
	return holdsKind(argument, ValueKind::Record) && !isRuntime(argument);
}

static void describeShape(std::ostringstream& out, const Value& value);

static void describeFields(std::ostringstream& out, const Value& record) {
	out << '{';
	for (std::size_t i = 0; i < record.items.size(); ++i) {
		out << recordFields(record)[i] << '=';
		describeShape(out, record.items[i]);
		out << ',';
	}
	out << '}';
}

static void describeShape(std::ostringstream& out, const Value& value) {
	if (value.kind == ValueKind::Record) {
		describeFields(out, value);
		return;
	}
	if (value.kind != ValueKind::List) {
		return;
	}
	out << '[' << value.items.size();
	for (const Value& item : value.items) {
		describeShape(out, item);
	}
	out << ']';
}

static void describe(std::ostringstream& out, const Value& value) {
	if (value.kind == ValueKind::List) {
		out << '[';
		for (const Value& item : value.items) {
			describe(out, item);
			out << ',';
		}
		out << ']';
		return;
	}
	if (value.kind == ValueKind::Word) {
		out << wordOf(value);
		return;
	}
	out << value.number << '/' << value.material;
}

static void describeArgument(std::ostringstream& out, const Value& argument) {
	if (isRuntime(argument)) {
		out << '#';
		describeShape(out, argument);
		return;
	}
	describe(out, argument);
}

static std::string specialisationKey(const Pattern& pattern) {
	std::ostringstream out;
	out.precision(17);
	out << pattern.function->text << '(';
	for (const Value& argument : pattern.arguments) {
		describeArgument(out, argument);
		out << ',';
	}
	out << ')';
	return out.str();
}

static Value argumentValue(Compiler& compiler, const Value& argument) {
	if (!isRuntime(argument)) {
		return argument;
	}
	if (argument.kind == ValueKind::Number) {
		const std::uint32_t index = compiler.program.arguments++;

		const Step argument = {
			.opcode = Opcode::Argument,
			.a      = std::uint16_t(index),
			.b      = 0,
			.c      = 0,
			.value  = 0,
			.leaf   = noLeaf,
		};

		return slotValue(pushStep(compiler, argument));
	}
	Value value = argument;
	for (Value& item : value.items) {
		item = argumentValue(compiler, item);
	}
	return value;
}

static std::vector<Value> argumentValues(Compiler& compiler, const std::vector<Value>& arguments) {
	std::vector<Value> values;
	for (const Value& argument : arguments) {
		values.push_back(argumentValue(compiler, argument));
	}
	return values;
}

static Value inputVector(Compiler& compiler, Opcode x) {
	std::vector<Value> items;
	for (int i = 0; i < 3; ++i) {
		const Step input = {
			.opcode = Opcode(int(x) + i),
			.a      = 0,
			.b      = 0,
			.c      = 0,
			.value  = 0,
			.leaf   = noLeaf,
		};

		items.push_back(slotValue(pushStep(compiler, input)));
	}
	return listValue(std::move(items));
}

static void startProgram(Compiler& compiler, const Pattern& pattern) {
	compiler.program.name = pattern.function->text;
	compiler.point        = inputVector(compiler, Opcode::PointX);
	compiler.normal       = inputVector(compiler, Opcode::NormalX);
}

static Compiler emptyCompiler() {
	const Program program = {
		.name      = {},
		.steps     = {},
		.result    = 0,
		.arguments = 0,
	};

	return Compiler {
		.program   = program,
		.constants = {},
		.point     = numberValue(0),
		.normal    = numberValue(0),
		.reads     = {},
	};
}

static Compiler compileFunction(Evaluator& evaluator, const Pattern& pattern) {
	Compiler compiler            = emptyCompiler();
	Compiler* const saved        = evaluator.compiler;
	evaluator.compiler           = &compiler;
	std::vector<Value> arguments = argumentValues(compiler, pattern.arguments);
	startProgram(compiler, pattern);

	const Invocation invocation = {
		.definition = *pattern.function,
		.context    = rootContext(),
		.location   = pattern.location,
	};

	const Value result = inlineFunction(evaluator, invocation, std::move(arguments));
	if (result.kind != ValueKind::Number) {
		fail(pattern.function->location, pattern.function->text + " must return a number");
	}
	if (compiler.program.steps.size() > mostProgramSteps) {
		fail(pattern.location, pattern.function->text + " has more than 65535 steps");
	}
	compiler.program.result = slotOf(evaluator, result);
	evaluator.compiler      = saved;
	return compiler;
}

static std::optional<std::uint32_t> heldProgram(Evaluator& evaluator, const std::string& key) {
	const auto found = evaluator.specialised.find(key);
	if (found == evaluator.specialised.end()) {
		return std::nullopt;
	}
	for (const Specialisation& held : found->second) {
		if (readsHold(evaluator, held.reads)) {
			return held.program;
		}
	}
	return std::nullopt;
}

static std::uint32_t compiledProgram(Evaluator& evaluator, const Pattern& pattern, const std::string& key) {
	const Compiler compiled = compileFunction(evaluator, pattern);
	evaluator.scene.programs.push_back(compiled.program);

	const Specialisation made = {
		.program = std::uint32_t(evaluator.scene.programs.size() - 1),
		.reads   = compiled.reads,
	};

	evaluator.specialised[key].push_back(made);
	return made.program;
}

std::uint32_t specialise(Evaluator& evaluator, const Pattern& pattern) {
	if (failed()) {
		return 0;
	}
	if (anyHolds(pattern.arguments, ValueKind::Network)) {
		fail(pattern.location, "a surface takes no network");
		return 0;
	}
	if (std::any_of(pattern.arguments.begin(), pattern.arguments.end(), unpassable)) {
		fail(pattern.location, "a record passed to a surface holds only numbers and lists of numbers");
		return 0;
	}
	if (anyHolds(pattern.arguments, ValueKind::Coat)) {
		fail(pattern.location, "a surface takes no coat");
		return 0;
	}
	const std::string key = specialisationKey(pattern);
	if (const std::optional<std::uint32_t> held = heldProgram(evaluator, key)) {
		return *held;
	}
	return compiledProgram(evaluator, pattern, key);
}

static void pushArgument(Evaluator& evaluator, const Value& argument) {
	if (argument.kind == ValueKind::Number) {
		evaluator.scene.arguments.push_back(argument.number);
		return;
	}
	for (const Value& item : argument.items) {
		pushArgument(evaluator, item);
	}
}

void pushArguments(Evaluator& evaluator, const std::vector<Value>& arguments) {
	for (const Value& argument : arguments) {
		if (isRuntime(argument)) {
			pushArgument(evaluator, argument);
		}
	}
}

}
