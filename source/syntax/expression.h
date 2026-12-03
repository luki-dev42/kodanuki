#pragma once

#include "syntax/evaluator.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * The arguments of a call, evaluated.
 */
struct Arguments {
	/**
	 * The arguments without a name, in order.
	 */
	std::vector<Value> positional;
	/**
	 * The arguments given by name.
	 */
	std::map<std::string, Value> named;
};

/**
 * A call of a built-in with its arguments evaluated.
 */
struct Call {
	/**
	 * The arguments.
	 */
	const Arguments& arguments;
	/**
	 * The call as written: its name, its built-in and where it stands.
	 */
	const Expression& expression;
};

/**
 * A call of a surface, a shape or a function to run, besides its
 * arguments.
 */
struct Invocation {
	/**
	 * The definition.
	 */
	const Statement& definition;
	/**
	 * The context its shapes are emitted in.
	 */
	const Context& context;
	/**
	 * Where it was called, for errors.
	 */
	Location location;
};

/**
 * Run a surface's or a function's body where it is called, inside the
 * surface being compiled or, for a function, at load time, and return
 * the value it returns. It fails where the body never returns.
 *
 * @param evaluator The evaluator.
 * @param call The definition, the context its shapes are emitted in and
 *        where it was called.
 * @param arguments The arguments, in order, moved into the parameters.
 */
Value inlineFunction(Evaluator& evaluator, const Invocation& call, std::vector<Value> arguments);

/**
 * Return whether a value may stand in one list with a first element:
 * both records of the same fields, or neither a record; it fails
 * otherwise.
 *
 * @param first The list's first element.
 * @param item The value.
 * @param location Where it stands, for errors.
 */
bool matchingRecords(const Value& first, const Value& item, const Location& location);

/**
 * Return whether an operand points into the value an evaluation held for
 * it.
 *
 * @param value The operand, or null for a known number.
 * @param held The value held.
 */
bool heldIn(const Value* value, const std::optional<Value>& held);

/**
 * Evaluate an expression as an operand without copying what it reads.
 *
 * It returns null with the number where the operand is a known number,
 * else a pointer to its value: into a binding where it names one, or
 * into the value held. A pointer into the bindings holds only until the
 * next evaluation that may call a definition.
 *
 * @param evaluator The evaluator.
 * @param expression The expression.
 * @param held Where a value made by the evaluation is kept (rule 46).
 * @param number Where a known number is written (rule 46).
 */
const Value* evaluatedOperand(Evaluator& evaluator, const Expression& expression, std::optional<Value>& held, double& number);

/**
 * Return the value of an expression; after an error, the number 0.
 *
 * @param evaluator The evaluator.
 * @param expression The expression.
 */
Value evaluateExpression(Evaluator& evaluator, const Expression& expression);

/**
 * Evaluate the arguments of a call, in order.
 *
 * @param evaluator The evaluator.
 * @param call The call.
 */
Arguments evaluateArguments(Evaluator& evaluator, const Expression& call);

/**
 * Return a positional argument of a call, failing where the call has
 * fewer.
 *
 * @param call The call and its arguments.
 * @param index The argument's index, from 0.
 */
Value positional(const Call& call, std::size_t index);

/**
 * Fail unless a call has exactly a count of positional arguments and no
 * named ones.
 *
 * @param call The call and its arguments.
 * @param count The count.
 */
void expectCount(const Call& call, std::size_t count);

/**
 * Run a surface's, a shape's or a function's body with its parameters
 * bound to the arguments.
 *
 * The body runs in a block of its own that sees no binding of its caller
 * below the top level; a function binds nothing at the top level.
 *
 * @param evaluator The evaluator.
 * @param call The definition, the context its shapes are emitted in and
 *        where it was called.
 * @param arguments The arguments, in order, moved into the parameters.
 */
void runDefinition(Evaluator& evaluator, const Invocation& call, std::vector<Value> arguments);

/**
 * Return the value of a call of a built-in.
 *
 * @param evaluator The evaluator.
 * @param call The call and its arguments.
 */
Value builtinValue(Evaluator& evaluator, const Call& call);

/**
 * Return the first of some named values whose name is not among the
 * known names, by name, or an empty name where every one is known.
 *
 * @param given The named values.
 * @param known The known names.
 */
std::string unknownName(const std::map<std::string, Value>& given, const std::vector<std::string>& known);

/**
 * Return whether no argument of a call is given by name.
 *
 * @param modifier The call.
 */
bool unnamedItems(const Expression& modifier);

/**
 * Return the values a loop runs over: the whole numbers of a range
 * `a..b`, known when the scene loads, or the elements of a list.
 *
 * @param evaluator The evaluator.
 * @param source The range or the list.
 */
std::vector<Value> loopValues(Evaluator& evaluator, const Expression& source);

}
