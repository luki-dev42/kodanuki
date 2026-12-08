#pragma once

#include "syntax/evaluator.h"
#include "syntax/parser.h"

#include <string>
#include <vector>

namespace kodanuki {

/**
 * Fail as `tiles may not ...` where a tile is running.
 *
 * @param evaluator The evaluator.
 * @param location Where it stands, for errors.
 * @param what What tiles may not do.
 */
void refusedInTiles(const Evaluator& evaluator, const Location& location, const std::string& what);

/**
 * Return the path a file names another by: the path as written where it
 * is absolute, else beside the file that names it.
 *
 * @param from The file that names it.
 * @param path The path as written.
 */
std::string importedPath(const std::string& from, const std::string& path);

/**
 * Run statements in order, stopping at an error, a `return` or a bare
 * `return;`.
 *
 * @param evaluator The evaluator.
 * @param body The statements.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 */
void runBlock(Evaluator& evaluator, const std::vector<Statement>& body, const Context& context);

/**
 * Read, parse and run a file at the top level, once: a file already
 * imported is not run again.
 *
 * @param evaluator The evaluator.
 * @param path The file.
 * @param location Where it is imported, for errors.
 */
void runFile(Evaluator& evaluator, const std::string& path, const Location& location);

}
