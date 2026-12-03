#pragma once

#include "syntax/parser.h"

#include <string>

namespace kodanuki {

/**
 * Note an error of the load running on this thread as
 * `file:line:column: message`, unless that load has met one already.
 *
 * The first error is the load's result (rule 19): the caller returns at
 * once with a neutral value, the parser then sees only the end of the
 * text, and the evaluator runs no further statement or expression, so
 * the load ends quickly and loadScene returns the error as a value.
 *
 * @param location Where the error stands.
 * @param message What is wrong.
 */
void fail(const Location& location, const std::string& message);

/**
 * Whether the load running on this thread has met an error.
 */
bool failed();

/**
 * Return the first error the load running on this thread met, empty
 * when it met none, and forget it, so the thread's next load starts
 * clean.
 */
std::string takenFailure();

}
