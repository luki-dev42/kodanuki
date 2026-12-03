#pragma once

#include "syntax/evaluator.h"
#include "syntax/parser.h"

#include <vector>

namespace kodanuki {

/**
 * A lattice of copies, as `repeat(count = ..., step = ...)` asks.
 */
struct RepeatCall {
	/**
	 * How many copies along each axis of the block's space, one or more
	 * each.
	 */
	int counts[3];
	/**
	 * How far one copy stands from the one before it along each axis of
	 * the block's space, in world space: the step along that axis turned
	 * and scaled by the placement around the block.
	 */
	double steps[3][3];
	/**
	 * Where the statement stands, for errors.
	 */
	Location location;
};

/**
 * A lattice to emit: the call, its block and the context around it.
 */
struct Repetition {
	/**
	 * The counts and the steps.
	 */
	const RepeatCall& call;
	/**
	 * The statements of the block.
	 */
	const std::vector<Statement>& block;
	/**
	 * The placement, paint and coats around the block, and where its
	 * shapes go.
	 */
	const Context& context;
};

/**
 * Run a lattice's block once and emit its shapes once per copy.
 *
 * The block runs once, so everything it draws or changes happens once
 * and every copy is alike. Its nodes are then copied for each copy but
 * the first, x fastest, then y, then z: the same programs, arguments,
 * materials and coats, every leaf's placement moved by the copy's
 * steps. The copies stand side by side: inside a shape one hard merge,
 * at the top level separate objects.
 *
 * @param evaluator The evaluator.
 * @param repetition The call, the block and the context.
 */
void emitRepeated(Evaluator& evaluator, const Repetition& repetition);

/**
 * Fail where a statement that emits shapes stands in a surface or a
 * function, which only compute.
 *
 * @param evaluator The evaluator.
 * @param statement The statement.
 */
void expectBuilding(const Evaluator& evaluator, const Statement& statement);

/**
 * Run a call standing as a statement: print, a shape, or a surface
 * emitted as a leaf.
 *
 * @param evaluator The evaluator.
 * @param statement The statement of the call.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 */
void runCall(Evaluator& evaluator, const Statement& statement, const Context& context);

/**
 * Run a statement with modifiers: its body in the modified context, its
 * shapes merged inside a shape.
 *
 * @param evaluator The evaluator.
 * @param place The statement.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 */
void runPlace(Evaluator& evaluator, const Statement& place, const Context& context);

/**
 * Run a join, merge, cut, clip or repeat: its body's shapes joined into
 * one node.
 *
 * @param evaluator The evaluator.
 * @param join The statement.
 * @param context The placement, paint and coats around it, and where its
 *        shapes go.
 */
void runJoin(Evaluator& evaluator, const Statement& join, const Context& context);

}
