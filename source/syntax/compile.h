#pragma once

#include "sdf/program.h"
#include "syntax/evaluator.h"
#include "syntax/operation.h"
#include "syntax/value.h"

#include <cstdint>
#include <vector>

namespace kodanuki {

/**
 * Return the program of a surface called with arguments.
 *
 * The program is compiled once for each surface and distinct set of
 * arguments and served again while the names its compile read outside
 * the surface hold what they held (Specialisation). It fails for
 * arguments a surface cannot take: a network, a coat, or a record that
 * holds anything but numbers and lists of numbers.
 *
 * @param evaluator The evaluator.
 * @param pattern The surface and its arguments.
 */
std::uint32_t specialise(Evaluator& evaluator, const Pattern& pattern);

/**
 * Append the numbers of the arguments a program reads when it runs to
 * the scene's arguments.
 *
 * Every number, and the numbers of every list or record of numbers, are
 * appended in order; any other argument is compiled into the program and
 * appends nothing.
 *
 * @param evaluator The evaluator.
 * @param arguments The arguments of the call.
 */
void pushArguments(Evaluator& evaluator, const std::vector<Value>& arguments);

/**
 * Return the register that holds a number in the function being
 * compiled, adding a constant step for a known number.
 *
 * @param evaluator The evaluator.
 * @param value The number.
 */
std::uint32_t slotOf(Evaluator& evaluator, const Value& value);

/**
 * Append a step to the program being compiled and return its register.
 *
 * @param compiler The function being compiled (rule 46).
 * @param step The step.
 */
std::uint32_t pushStep(Compiler& compiler, const Step& step);

/**
 * Return a number held in a register of the function being compiled.
 *
 * @param slot The register.
 */
Value slotValue(std::uint32_t slot);

/**
 * Append a step of an operation to the surface being compiled and return
 * its register as a number.
 *
 * Each operand is held in a register, a known one as a constant.
 *
 * @param evaluator The evaluator.
 * @param operation The opcode, the operands and where it was written.
 */
Value emitOperation(Evaluator& evaluator, const Operation& operation);

}
