#pragma once

#include "syntax/evaluator.h"
#include "syntax/parser.h"
#include "syntax/value.h"

#include <string>
#include <vector>

namespace kodanuki {

/**
 * Whether every name a compile read outside its surface holds what it
 * held then: bound to the same value, or still unbound. In a tile, each
 * top-level name counts as read by the tile.
 *
 * @param evaluator The evaluator.
 * @param reads The names and what they held.
 */
bool readsHold(Evaluator& evaluator, const std::vector<OuterRead>& reads);

/**
 * Open a block below the top level, whose bindings closeBlock() drops.
 *
 * @param evaluator The evaluator.
 */
void openBlock(Evaluator& evaluator);

/**
 * Close the innermost block and drop its bindings.
 *
 * @param evaluator The evaluator.
 */
void closeBlock(Evaluator& evaluator);

/**
 * Bind a name in the innermost block.
 *
 * @param evaluator The evaluator.
 * @param name The name, as written in the parsed statements, which
 *        outlive the binding.
 * @param value Its value.
 */
void bindLocal(Evaluator& evaluator, const std::string& name, Value value);

/**
 * Return the value a scope binds to a name, or null where it binds none
 * or there is no scope.
 *
 * @param scope The bindings, or null.
 * @param name The name.
 */
const Value* readInScope(const Scope* scope, const std::string& name);

/**
 * Return the value the bindings shared by the running tile's block bind
 * to a name, or null.
 *
 * @param evaluator The evaluator.
 * @param name The name.
 */
const Value* sharedName(const Evaluator& evaluator, const std::string& name);

/**
 * Return whether a name is one only tiles bind: `tile`, `tile_origin`,
 * `tile_step` or `tolerance`.
 *
 * @param name The name.
 */
bool tileBinding(const std::string& name);

/**
 * Return where the value of a name is held, or null where none binds it.
 *
 * A local of the running definition comes first, then the running tile's
 * bindings, the top level and the bindings its block shares. A read
 * outside the surface being compiled is noted for its specialisation,
 * and a read of `time` marks the file as timed.
 *
 * @param evaluator The evaluator.
 * @param name The name.
 */
const Value* namedPlace(Evaluator& evaluator, const std::string& name);

/**
 * Return what a name bound nowhere reads as.
 *
 * It reads as `pi`, or as the point `p` and the normal `n` in a surface;
 * a tile's name outside a tile fails; any other name is a word.
 *
 * @param evaluator The evaluator.
 * @param expression The name.
 */
Value unboundName(Evaluator& evaluator, const Expression& expression);

/**
 * Return the value of a name (namedPlace(), unboundName()).
 *
 * @param evaluator The evaluator.
 * @param expression The name.
 */
Value lookup(Evaluator& evaluator, const Expression& expression);

/**
 * Return whether a `let` binds below the top level only, as in a
 * function or a surface being compiled.
 *
 * @param evaluator The evaluator.
 */
bool bindsLocally(const Evaluator& evaluator);

/**
 * Return where a `let` of a name rebinds it, or null where it binds it
 * anew.
 *
 * It rebinds the visible local, or, where the definition may bind the
 * top level, the top-level binding.
 *
 * @param evaluator The evaluator.
 * @param name The name.
 */
Value* boundPlace(Evaluator& evaluator, const std::string& name);

/**
 * Bind a name as a `let` does.
 *
 * A bound name is rebound where it is bound (boundPlace()). Otherwise it
 * is bound at the top level where no block is open, or where the
 * definition may bind the top level and the running tile's block shares
 * the name, and in the innermost block otherwise.
 *
 * @param evaluator The evaluator.
 * @param name The name.
 * @param value Its value.
 */
void bind(Evaluator& evaluator, const std::string& name, Value value);

/**
 * Run statements in a block of their own, whose bindings end with it.
 *
 * @param evaluator The evaluator.
 * @param body The statements.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 */
void runScoped(Evaluator& evaluator, const std::vector<Statement>& body, const Context& context);

/**
 * Run the body of an `if` whose condition is not known when the scene
 * loads, inside a surface being compiled.
 *
 * The body runs, and every binding it changed becomes a select between
 * its new and its old value by the condition. A `return` in it fails.
 *
 * @param evaluator The evaluator.
 * @param branch The if statement.
 * @param condition The condition, held in a register.
 */
void runUnknownIf(Evaluator& evaluator, const Statement& branch, const Value& condition);

}
