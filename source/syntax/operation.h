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
 * Return a step on its operands, folded or compiled.
 *
 * Known operands are folded; otherwise the step is compiled into the
 * surface being compiled. Where an operand is a list the step applies to
 * each element, a number spreading over every element.
 *
 * @param evaluator The evaluator.
 * @param operation The opcode, the operands and where it was written.
 */
Value apply(Evaluator& evaluator, const Operation& operation);

/**
 * Return a step on two operands (apply()), the third left unused.
 *
 * @param evaluator The evaluator.
 * @param opcode What the step does.
 * @param a The first operand.
 * @param b The second operand.
 * @param location Where it was written, for errors.
 */
Value applied(Evaluator& evaluator, Opcode opcode, const Value& a, const Value& b, const Location& location);

/**
 * Return the elements of a list combined by an operation, first to last.
 *
 * `all`, `any` and a sum read lists so. A value that is no list, or an
 * empty list, comes back as it is.
 *
 * @param evaluator The evaluator.
 * @param operation The opcode and the list as its first operand.
 */
Value foldList(Evaluator& evaluator, const Operation& operation);

/**
 * Return the dot product of two vectors.
 *
 * @param evaluator The evaluator.
 * @param operation The two vectors as its first two operands.
 */
Value dotValue(Evaluator& evaluator, const Operation& operation);

/**
 * Return the length of a vector, or the magnitude of a number.
 *
 * @param evaluator The evaluator.
 * @param a The vector or the number.
 * @param location Where it stands, for errors.
 */
Value lengthValue(Evaluator& evaluator, const Value& a, const Location& location);

/**
 * Return the cross product of two vectors of three numbers.
 *
 * @param evaluator The evaluator.
 * @param operation The two vectors as its first two operands.
 */
Value crossValue(Evaluator& evaluator, const Operation& operation);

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
 * Return `select(condition, a, b)`, which may pick only numbers and
 * lists of numbers by a condition not known when the scene loads.
 *
 * @param evaluator The evaluator.
 * @param operation The condition, then the two values.
 */
Value pickedValue(Evaluator& evaluator, const Operation& operation);

/**
 * Return `clamp(x, low, high)`: x raised to low, then lowered to high.
 *
 * @param evaluator The evaluator.
 * @param operation x, low and high.
 */
Value clampValue(Evaluator& evaluator, const Operation& operation);

/**
 * Return `mix(a, b, t)`: a plus t times the way from a to b.
 *
 * @param evaluator The evaluator.
 * @param operation a, b and t.
 */
Value mixValue(Evaluator& evaluator, const Operation& operation);

/**
 * Return a vector divided by its length.
 *
 * @param evaluator The evaluator.
 * @param operation The vector as its first operand.
 */
Value normalizeValue(Evaluator& evaluator, const Operation& operation);

/**
 * Return how many elements a list has, failing for any other value.
 *
 * @param operation The list as its first operand.
 */
Value countValue(const Operation& operation);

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
