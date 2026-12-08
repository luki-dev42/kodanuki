#pragma once

#include "sdf/program.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <cstddef>

namespace kodanuki {

/**
 * One step of a built-in to fold when its operands are known, or to
 * compile otherwise.
 */
struct Operation {
	/**
	 * What the step does.
	 */
	Opcode opcode;
	/**
	 * The first operand.
	 */
	const Value& a;
	/**
	 * The second operand.
	 */
	const Value& b;
	/**
	 * The third operand.
	 */
	const Value& c;
	/**
	 * Where it was written, for errors.
	 */
	Location location;
};

/**
 * The known operands of a step, as fold() reads them.
 */
struct Numbers {
	/**
	 * The first operand.
	 */
	double a;
	/**
	 * The second operand.
	 */
	double b;
	/**
	 * The third operand.
	 */
	double c;
};

/**
 * How a built-in runs as an operation on its arguments.
 */
struct BuiltinStep {
	/**
	 * What its operation does; a built-in that builds its own steps from
	 * its operands carries Add, And, Or or Select here.
	 */
	Opcode opcode;
	/**
	 * How many positional arguments it takes, 0 for a built-in that is no
	 * operation.
	 */
	std::size_t count;
	/**
	 * Whether the numeric fast path (numericCall()) serves it.
	 */
	bool numeric;
};

/**
 * Return what a step gives for known operands, as the program would
 * compute it; 0 for an opcode that reads no operands.
 *
 * @param opcode What the step does.
 * @param n The operands.
 */
double fold(Opcode opcode, const Numbers& n);

/**
 * Return a step on two operands, the third left unused; a list operand
 * is taken item by item.
 *
 * @param evaluator The evaluator.
 * @param opcode What the step does.
 * @param a The first operand.
 * @param b The second operand.
 * @param location Where it was written, for errors.
 */
Value applied(Evaluator& evaluator, Opcode opcode, const Value& a, const Value& b, const Location& location);

/**
 * Return an operation of a call's positional arguments, failing unless
 * it has exactly as many as the operation reads and no named ones.
 *
 * @param call The call and its arguments.
 * @param opcode What the step does.
 * @param count How many operands it reads, 1 to 3.
 */
Operation operationOf(const Call& call, Opcode opcode, std::size_t count);

/**
 * Return the second operand where the first is not 0 and the third
 * otherwise: picked where the condition is known, a select step
 * otherwise.
 *
 * @param evaluator The evaluator.
 * @param operation The condition, then the two values.
 */
Value selectValue(Evaluator& evaluator, const Operation& operation);

/**
 * Return how a built-in runs as an operation: its opcode, how many
 * arguments it takes and whether the numeric fast path serves it; a
 * count of 0 for a built-in that is no operation.
 *
 * @param builtin The built-in.
 */
BuiltinStep builtinStep(Builtin builtin);

/**
 * Return the value of a built-in that runs as an operation
 * (builtinStep()) on its operands.
 *
 * @param evaluator The evaluator.
 * @param builtin The built-in.
 * @param operation Its opcode, its arguments as the operands and where it
 *        was written.
 */
Value operationValue(Evaluator& evaluator, Builtin builtin, const Operation& operation);

/**
 * Return whether a call is of a built-in the numeric fast path serves,
 * with as many positional arguments as it takes.
 *
 * @param call The call.
 */
bool numericCall(const Expression& call);

/**
 * Return a call of a built-in on numbers (numericCall()) without
 * building a list of its arguments.
 *
 * Where every argument is known it is folded at once; otherwise the
 * built-in runs on the arguments.
 *
 * @param evaluator The evaluator.
 * @param call The call.
 */
Value numericCallValue(Evaluator& evaluator, const Expression& call);

}
