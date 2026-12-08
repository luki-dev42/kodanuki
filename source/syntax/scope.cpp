#include "syntax/scope.h"

#include "syntax/evaluator.h"
#include "syntax/failure.h"
#include "syntax/operation.h"
#include "syntax/parser.h"
#include "syntax/statements.h"
#include "syntax/value.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kodanuki {

static Value* findInScope(Scope& scope, const std::string& name) {
	const auto found = scope.find(name);
	return found == scope.end() ? nullptr : &found->second;
}

static std::size_t visibleStart(const Evaluator& evaluator) {
	return evaluator.base < evaluator.blocks.size() ? evaluator.blocks[evaluator.base] : evaluator.locals.size();
}

static bool namedAs(const Binding& binding, const std::string& name) {
	const std::string& bound = *binding.name;
	return &bound == &name || (bound.size() == name.size() && bound[0] == name[0] && bound == name);
}

static Value* findLocal(Evaluator& evaluator, const std::string& name) {
	const std::size_t start = visibleStart(evaluator);
	for (std::size_t i = evaluator.locals.size(); i > start; --i) {
		if (namedAs(evaluator.locals[i - 1], name)) {
			return &evaluator.locals[i - 1].value;
		}
	}
	return nullptr;
}

void openBlock(Evaluator& evaluator) {
	evaluator.blocks.push_back(evaluator.locals.size());
}

void closeBlock(Evaluator& evaluator) {
	evaluator.locals.erase(evaluator.locals.begin() + std::ptrdiff_t(evaluator.blocks.back()), evaluator.locals.end());
	evaluator.blocks.pop_back();
}

void bindLocal(Evaluator& evaluator, const std::string& name, Value value) {
	evaluator.locals.emplace_back(&name, std::move(value));
}

static Value* findTop(Evaluator& evaluator, const std::string& name) {
	if (evaluator.tiled) {
		evaluator.reads.names.insert(name);
	}
	return findInScope(evaluator.top, name);
}

static Value* findName(Evaluator& evaluator, const std::string& name) {
	if (Value* found = findLocal(evaluator, name)) {
		return found;
	}
	return findTop(evaluator, name);
}

const Value* readInScope(const Scope* scope, const std::string& name) {
	if (!scope) {
		return nullptr;
	}
	const auto found = scope->find(name);
	return found == scope->end() ? nullptr : &found->second;
}

const Value* sharedName(const Evaluator& evaluator, const std::string& name) {
	return readInScope(evaluator.shared, name);
}

static void noteTolerance(Evaluator& evaluator, const std::string& name) {
	if (evaluator.tiled && name == "tolerance") {
		evaluator.reads.tolerance = true;
	}
}

static const Value* outerName(Evaluator& evaluator, const std::string& name) {
	if (const Value* found = readInScope(evaluator.tile, name)) {
		noteTolerance(evaluator, name);
		return found;
	}
	if (const Value* found = findTop(evaluator, name)) {
		return found;
	}
	return sharedName(evaluator, name);
}

static bool readNoted(const Compiler& compiler, const std::string& name) {
	return std::any_of(compiler.reads.begin(), compiler.reads.end(), [&](const OuterRead& read) {
		return read.name == name;
	});
}

static void noteRead(Evaluator& evaluator, const std::string& name, const Value* value) {
	if (!evaluator.compiler || readNoted(*evaluator.compiler, name)) {
		return;
	}

	const OuterRead read = {
		.name  = name,
		.bound = value != nullptr,
		.value = value ? *value : numberValue(0),
	};

	evaluator.compiler->reads.push_back(read);
}

static bool readHolds(Evaluator& evaluator, const OuterRead& read) {
	const Value* value = outerName(evaluator, read.name);
	return value ? read.bound && sameValue(*value, read.value) : !read.bound;
}

bool readsHold(Evaluator& evaluator, const std::vector<OuterRead>& reads) {
	return std::all_of(reads.begin(), reads.end(), [&](const OuterRead& read) {
		return readHolds(evaluator, read);
	});
}

bool tileBinding(const std::string& name) {
	return name == "tile" || name == "tile_origin" || name == "tile_step" || name == "tolerance";
}

static std::optional<Value> builtinName(const Evaluator& evaluator, const std::string& name) {
	if (name == "pi") {
		return numberValue(3.14159265358979323846);
	}
	if (evaluator.compiler && name == "p") {
		return evaluator.compiler->point;
	}
	if (evaluator.compiler && name == "n") {
		return evaluator.compiler->normal;
	}
	return std::nullopt;
}

const Value* namedPlace(Evaluator& evaluator, const std::string& name) {
	evaluator.timed = evaluator.timed || name == "time";
	if (const Value* found = findLocal(evaluator, name)) {
		return found;
	}
	const Value* outer = outerName(evaluator, name);
	noteRead(evaluator, name, outer);
	return outer;
}

Value unboundName(Evaluator& evaluator, const Expression& expression) {
	const std::string& name = expression.text;
	if (std::optional<Value> builtin = builtinName(evaluator, name)) {
		return *builtin;
	}
	if (tileBinding(name)) {
		fail(expression.location, name + " is known only inside tiles");
	}
	Value word = valueOfKind(ValueKind::Word);
	word.word  = &name;
	return word;
}

Value lookup(Evaluator& evaluator, const Expression& expression) {
	if (const Value* found = namedPlace(evaluator, expression.text)) {
		return *found;
	}
	return unboundName(evaluator, expression);
}

bool bindsLocally(const Evaluator& evaluator) {
	return evaluator.isolated || evaluator.compiler;
}

Value* boundPlace(Evaluator& evaluator, const std::string& name) {
	return bindsLocally(evaluator) ? findLocal(evaluator, name) : findName(evaluator, name);
}

void bind(Evaluator& evaluator, const std::string& name, Value value) {
	if (Value* found = boundPlace(evaluator, name)) {
		*found = std::move(value);
		return;
	}
	const bool local  = bindsLocally(evaluator);
	const bool shared = !local && sharedName(evaluator, name);
	if (shared || evaluator.blocks.empty()) {
		evaluator.top[name] = std::move(value);
		return;
	}
	bindLocal(evaluator, name, std::move(value));
}

void runScoped(Evaluator& evaluator, const std::vector<Statement>& body, const Context& context) {
	openBlock(evaluator);
	runBlock(evaluator, body, context);
	closeBlock(evaluator);
}

static const Value* valueBefore(const Evaluator& evaluator, const Scope& before, const std::string& name) {
	const auto old = before.find(name);
	if (old != before.end()) {
		return &old->second;
	}
	return sharedName(evaluator, name);
}

struct Bindings {
	Scope top;
	std::vector<Binding> locals;
};

static void mergeValue(Evaluator& evaluator, const Operation& select, const Value& old, Value& after) {
	if (sameValue(old, after)) {
		return;
	}

	const Operation operands = {
		.opcode   = Opcode::Select,
		.a        = select.a,
		.b        = after,
		.c        = old,
		.location = select.location,
	};

	after = selectValue(evaluator, operands);
}

static void mergeBranch(Evaluator& evaluator, const Bindings& before, const Operation& select) {
	for (auto& [name, after] : evaluator.top) {
		if (const Value* old = valueBefore(evaluator, before.top, name)) {
			mergeValue(evaluator, select, *old, after);
		}
	}
	for (std::size_t i = 0; i < before.locals.size(); ++i) {
		mergeValue(evaluator, select, before.locals[i].value, evaluator.locals[i].value);
	}
}

void runUnknownIf(Evaluator& evaluator, const Statement& branch, const Value& condition) {
	const Bindings before = {
		.top    = evaluator.top,
		.locals = evaluator.locals,
	};

	runScoped(evaluator, branch.body, rootContext());
	if (evaluator.returned) {
		fail(branch.location, "a return inside an if not known when the scene loads; use select");
	}

	const Operation operands = {
		.opcode   = Opcode::Select,
		.a        = condition,
		.b        = zeroValue(),
		.c        = zeroValue(),
		.location = branch.location,
	};

	mergeBranch(evaluator, before, operands);
}

}
