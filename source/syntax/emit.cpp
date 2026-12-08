#include "syntax/emit.h"

#include "syntax/compile.h"
#include "syntax/evaluator.h"
#include "syntax/expression.h"
#include "syntax/failure.h"
#include "syntax/looks.h"
#include "syntax/parser.h"
#include "syntax/placement.h"
#include "syntax/scope.h"
#include "syntax/statements.h"
#include "syntax/value.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

static std::uint32_t pushNode(Scene& scene, const Node& node) {
	scene.nodes.push_back(node);
	return std::uint32_t(scene.nodes.size() - 1);
}

static void sinkNode(Evaluator& evaluator, const Context& context, std::uint32_t node) {
	std::vector<std::uint32_t>& sink = context.sink ? *context.sink : evaluator.scene.objects;
	sink.push_back(node);
}

static std::uint32_t materialOf(Evaluator& evaluator, const Context& context) {
	return context.material < 0 ? defaultMaterial(evaluator) : std::uint32_t(context.material);
}

static bool leadsAskew(Evaluator& evaluator, const Context& context) {
	return !evaluator.tiled && evaluator.looks.materials[materialOf(evaluator, context)].portal >= 0 && !scaledEvenly(context);
}

static void emitLeaf(Evaluator& evaluator, const Pattern& pattern, const Context& context) {
	if (!pattern.stops.empty() || pattern.world) {
		fail(pattern.location, "a ramp or world pattern is no shape");
		return;
	}
	if (leadsAskew(evaluator, context)) {
		fail(pattern.location, "a portal's shape is scaled the same along every axis");
		return;
	}

	const Leaf leaf = {
		.program   = specialise(evaluator, pattern),
		.arguments = std::uint32_t(evaluator.scene.arguments.size()),
		.placement = placementOf(context),
		.material  = materialOf(evaluator, context),
		.coats     = context.coats,
		.rules     = context.rules,
		.groups    = context.groups,
	};

	pushArguments(evaluator, pattern.arguments);
	evaluator.scene.leaves.push_back(leaf);
	const std::uint32_t index = std::uint32_t(evaluator.scene.leaves.size() - 1);

	const Node node = {
		.join     = Join::Leaf,
		.radius   = 0,
		.leaf     = index,
		.children = {},
	};

	sinkNode(evaluator, context, pushNode(evaluator.scene, node));
}

struct Group {
	Join join;
	double radius;
	const std::vector<Statement>& body;
	Location location;
};

static std::vector<std::uint32_t> collectChildren(Evaluator& evaluator, const std::vector<Statement>& body, const Context& context) {
	std::vector<std::uint32_t> children;
	Context inner = context;
	inner.sink    = &children;
	openBlock(evaluator);
	runBlock(evaluator, body, inner);
	closeBlock(evaluator);
	return children;
}

static void emitGroup(Evaluator& evaluator, const Group& group, const Context& context) {
	const std::vector<std::uint32_t> children = collectChildren(evaluator, group.body, context);
	if (children.empty()) {
		fail(group.location, "this emits no shape");
		return;
	}
	if (children.size() == 1 && group.join == Join::Merge) {
		sinkNode(evaluator, context, children[0]);
		return;
	}

	const Node joined = {
		.join     = group.join,
		.radius   = group.radius,
		.leaf     = 0,
		.children = children,
	};

	sinkNode(evaluator, context, pushNode(evaluator.scene, joined));
}

void expectBuilding(const Evaluator& evaluator, const Statement& statement) {
	if (evaluator.compiler || evaluator.isolated) {
		fail(statement.location, "a surface or a function only computes; shapes are emitted in a shape or at the top");
	}
}

static const Statement* findShape(const Evaluator& evaluator, const Expression& call) {
	const auto found   = evaluator.definitions.find(call.text);
	const bool isShape = found != evaluator.definitions.end() && found->second->kind == StatementKind::Shape;
	return isShape ? found->second : nullptr;
}

struct ShapeCall {
	const Statement& shape;
	const Expression& call;
};

static void runShape(Evaluator& evaluator, const ShapeCall& shapeCall, const Context& context);

static void runPrint(Evaluator& evaluator, const Expression& call) {
	if (evaluator.compiler) {
		fail(call.location, "a surface does not print");
		return;
	}
	const Arguments arguments = evaluateArguments(evaluator, call);
	if (!arguments.named.empty()) {
		fail(call.location, "print takes values, not named ones");
	}
	if (failed() || !evaluator.printed.insert(&call).second) {
		return;
	}
	std::ostringstream out;
	out << *call.location.file << ':' << call.location.line << ':';
	for (const Value& value : arguments.positional) {
		out << ' ';
		printValue(out, value);
	}
	std::fprintf(stderr, "%s\n", out.str().c_str());
}

void runCall(Evaluator& evaluator, const Statement& statement, const Context& context) {
	if (statement.expressions[0].builtin == Builtin::Print) {
		runPrint(evaluator, statement.expressions[0]);
		return;
	}
	expectBuilding(evaluator, statement);
	if (failed()) {
		return;
	}
	const Expression& call = statement.expressions[0];
	if (const Statement* shape = findShape(evaluator, call)) {
		const ShapeCall shapeCall = {
			.shape = *shape,
			.call  = call,
		};

		runShape(evaluator, shapeCall, context);
		return;
	}
	const Value value = evaluateExpression(evaluator, call);
	if (failed()) {
		return;
	}
	if (value.kind != ValueKind::Pattern) {
		fail(call.location, "only a surface or a shape can stand as a statement");
		return;
	}
	emitLeaf(evaluator, valuePattern(value), context);
}

static void runShape(Evaluator& evaluator, const ShapeCall& shapeCall, const Context& context) {
	Arguments arguments = evaluateArguments(evaluator, shapeCall.call);
	std::vector<std::uint32_t> children;
	Context inner = context;
	inner.sink    = &children;

	const Invocation invocation = {
		.definition = shapeCall.shape,
		.context    = inner,
		.location   = shapeCall.call.location,
	};

	runDefinition(evaluator, invocation, std::move(arguments.positional));
	evaluator.ended = false;
	if (children.empty()) {
		return;
	}

	const Node merged = {
		.join     = Join::Merge,
		.radius   = 0,
		.leaf     = 0,
		.children = children,
	};

	const std::uint32_t node = children.size() == 1 ? children[0] : pushNode(evaluator.scene, merged);

	sinkNode(evaluator, context, node);
}

static Context modifiedBy(Evaluator& evaluator, const std::vector<Expression>& modifiers, const Context& context) {
	Context inner = context;
	for (const Expression& modifier : modifiers) {
		inner = modified(evaluator, inner, modifier);
	}
	return inner;
}

void runPlace(Evaluator& evaluator, const Statement& place, const Context& context) {
	expectBuilding(evaluator, place);
	if (failed()) {
		return;
	}
	const Context inner = modifiedBy(evaluator, place.expressions, context);
	if (!context.sink) {
		runScoped(evaluator, place.body, inner);
		return;
	}

	const Group group = {
		.join     = Join::Merge,
		.radius   = 0,
		.body     = place.body,
		.location = place.location,
	};

	emitGroup(evaluator, group, inner);
}

static Join joinKind(JoinWord word) {
	switch (word) {
		case JoinWord::Merge: return Join::Merge;
		case JoinWord::Cut: return Join::Cut;
		default: return Join::Clip;
	}
}

static int repeatCount(double count, const Location& location) {
	if (!(count >= 1) || count != std::floor(count)) {
		fail(location, "a repeat count is a whole number of one or more");
		return 1;
	}
	return int(count);
}

static Value namedArgument(const Arguments& arguments, const std::string& name, const Location& location) {
	if (!arguments.positional.empty() || arguments.named.size() != 2 || !arguments.named.contains(name)) {
		fail(location, "repeat takes count and step");
		return numberValue(1);
	}
	return arguments.named.at(name);
}

static RepeatCall repeatCallOf(Evaluator& evaluator, const Expression& call, const Context& context) {
	const Arguments arguments        = evaluateArguments(evaluator, call);
	const std::vector<double> counts = vector3(namedArgument(arguments, "count", call.location), call.location);
	const std::vector<double> step   = vector3(namedArgument(arguments, "step", call.location), call.location);

	RepeatCall repeat = {
		.counts   = { 1, 1, 1 },
		.steps    = {},
		.location = call.location,
	};

	for (int axis = 0; axis < 3; ++axis) {
		repeat.counts[axis] = repeatCount(counts[std::size_t(axis)], call.location);
		for (int row = 0; row < 3; ++row) {
			repeat.steps[axis][row] = context.linear[row][axis] * step[std::size_t(axis)];
		}
	}
	return repeat;
}

static std::uint32_t copiedNode(Evaluator& evaluator, std::uint32_t index, const double offset[3]) {
	Scene& scene    = evaluator.scene;
	const Node node = scene.nodes[index];
	if (node.join != Join::Leaf) {
		Node copy     = node;
		copy.children = {};
		for (const std::uint32_t child : node.children) {
			copy.children.push_back(copiedNode(evaluator, child, offset));
		}
		return pushNode(scene, copy);
	}
	Leaf leaf = scene.leaves[node.leaf];
	for (int i = 0; i < 3; ++i) {
		leaf.placement.origin[i] += offset[i];
	}
	scene.leaves.push_back(leaf);
	Node copy = node;
	copy.leaf = std::uint32_t(scene.leaves.size() - 1);
	return pushNode(scene, copy);
}

static void copyOffset(const RepeatCall& call, const int at[3], double offset[3]) {
	for (int row = 0; row < 3; ++row) {
		offset[row] = call.steps[0][row] * at[0] + call.steps[1][row] * at[1] + call.steps[2][row] * at[2];
	}
}

static std::vector<std::uint32_t> repeatedCopies(Evaluator& evaluator, const RepeatCall& call, const std::vector<std::uint32_t>& first) {
	std::vector<std::uint32_t> copies = first;
	for (int k = 0; k < call.counts[2]; ++k) {
		for (int j = 0; j < call.counts[1]; ++j) {
			for (int i = 0; i < call.counts[0]; ++i) {
				if (i == 0 && j == 0 && k == 0) {
					continue;
				}
				const int at[3] = { i, j, k };
				double offset[3];
				copyOffset(call, at, offset);
				for (const std::uint32_t node : first) {
					copies.push_back(copiedNode(evaluator, node, offset));
				}
			}
		}
	}
	return copies;
}

static void sinkMerged(Evaluator& evaluator, const Context& context, const std::vector<std::uint32_t>& nodes) {
	if (!context.sink || nodes.size() == 1) {
		for (const std::uint32_t node : nodes) {
			sinkNode(evaluator, context, node);
		}
		return;
	}

	const Node merged = {
		.join     = Join::Merge,
		.radius   = 0,
		.leaf     = 0,
		.children = nodes,
	};

	sinkNode(evaluator, context, pushNode(evaluator.scene, merged));
}

static void emitRepeated(Evaluator& evaluator, const Repetition& repetition) {
	const std::vector<std::uint32_t> first = collectChildren(evaluator, repetition.block, repetition.context);
	if (first.empty()) {
		fail(repetition.call.location, "this emits no shape");
		return;
	}
	sinkMerged(evaluator, repetition.context, repeatedCopies(evaluator, repetition.call, first));
}

static void runRepeat(Evaluator& evaluator, const Statement& repeat, const Context& context) {
	const RepeatCall call = repeatCallOf(evaluator, repeat.expressions[0], context);

	const Repetition repetition = {
		.call    = call,
		.block   = repeat.body,
		.context = context,
	};

	emitRepeated(evaluator, repetition);
}

void runJoin(Evaluator& evaluator, const Statement& join, const Context& context) {
	expectBuilding(evaluator, join);
	if (failed()) {
		return;
	}
	if (join.join == JoinWord::Repeat) {
		runRepeat(evaluator, join, context);
		return;
	}
	const double radius = join.expressions.empty() ? 0 : floatOf(evaluateExpression(evaluator, join.expressions[0]), join.location);

	const Group group = {
		.join     = joinKind(join.join),
		.radius   = radius,
		.body     = join.body,
		.location = join.location,
	};

	emitGroup(evaluator, group, context);
}

}
