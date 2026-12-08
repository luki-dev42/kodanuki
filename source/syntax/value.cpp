#include "syntax/value.h"

#include "sdf/compare.h"
#include "syntax/failure.h"
#include "syntax/network.h"
#include "syntax/parser.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kodanuki {

Value valueOfKind(ValueKind kind) {
	return Value {
		.kind     = kind,
		.slot     = -1,
		.material = 0,
		.coat     = 0,
		.number   = 0,
		.items    = {},
		.shared   = nullptr,
		.word     = nullptr,
	};
}

Value numberValue(double number) {
	Value value  = valueOfKind(ValueKind::Number);
	value.number = number;
	return value;
}

const Value& zeroValue() {
	static const Value zero = numberValue(0);
	return zero;
}

Value listValue(std::vector<Value> items) {
	Value list = valueOfKind(ValueKind::List);
	list.items = std::move(items);
	return list;
}

static std::vector<std::size_t> sortedOrder(const std::vector<std::string>& names) {
	std::vector<std::size_t> order(names.size());
	std::iota(order.begin(), order.end(), 0);
	std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
		return names[a] < names[b];
	});
	return order;
}

Value recordValue(const std::vector<std::string>& names, const std::vector<Value>& items) {
	std::vector<std::string> fields;
	std::vector<Value> values;
	fields.reserve(names.size());
	values.reserve(names.size());
	for (const std::size_t i : sortedOrder(names)) {
		fields.push_back(names[i]);
		values.push_back(items[i]);
	}
	Value record  = valueOfKind(ValueKind::Record);
	record.items  = std::move(values);
	record.shared = std::make_shared<const std::vector<std::string>>(std::move(fields));
	return record;
}

Value networkValue(std::shared_ptr<const Network> network) {
	Value value  = valueOfKind(ValueKind::Network);
	value.shared = std::move(network);
	return value;
}

Value patternValue(const Pattern& pattern) {
	Value value  = valueOfKind(ValueKind::Pattern);
	value.shared = std::make_shared<const Pattern>(pattern);
	return value;
}

const std::vector<std::string>& recordFields(const Value& record) {
	return *static_cast<const std::vector<std::string>*>(record.shared.get());
}

const Pattern& valuePattern(const Value& value) {
	return *static_cast<const Pattern*>(value.shared.get());
}

const Network& valueNetwork(const Value& value) {
	return *static_cast<const Network*>(value.shared.get());
}

const std::string& wordOf(const Value& value) {
	static const std::string none;
	return value.word ? *value.word : none;
}

bool isKnown(const Value& value) {
	return value.kind == ValueKind::Number && value.slot < 0;
}

bool isRecord(const Value& value) {
	return value.kind == ValueKind::Record;
}

bool sameFields(const Value& a, const Value& b) {
	return a.shared == b.shared || (isRecord(a) && isRecord(b) && recordFields(a) == recordFields(b));
}

static bool sameItems(const Value& a, const Value& b) {
	if (a.items.size() != b.items.size()) {
		return false;
	}
	for (std::size_t i = 0; i < a.items.size(); ++i) {
		if (!sameValue(a.items[i], b.items[i])) {
			return false;
		}
	}
	return true;
}

bool sameValue(const Value& a, const Value& b) {
	const bool sameScalar = a.kind == b.kind && a.slot == b.slot && a.number == b.number;
	const bool sameObject = a.material == b.material && a.coat == b.coat && wordOf(a) == wordOf(b) && sameFields(a, b);
	return sameScalar && sameObject && sameItems(a, b);
}

const char* kindName(ValueKind kind) {
	switch (kind) {
		case ValueKind::Number: return "a number";
		case ValueKind::List: return "a list";
		case ValueKind::Record: return "a record";
		case ValueKind::Material: return "a material";
		case ValueKind::Coat: return "a coat";
		case ValueKind::Pattern: return "a pattern";
		case ValueKind::Word: return "a word";
		case ValueKind::Network: return "a network";
	}

	return "?";
}

void expectNumber(const Value& value, const Location& location) {
	if (value.kind == ValueKind::Word) {
		fail(location, "unknown name '" + wordOf(value) + "'");
	}
	if (value.kind != ValueKind::Number) {
		fail(location, std::string("expected a number, found ") + kindName(value.kind));
	}
}

Value listItem(const Value& list, std::size_t index, const Location& location) {
	if (list.kind != ValueKind::List || index >= list.items.size()) {
		fail(location, "index " + std::to_string(index) + " is outside the list");
		return numberValue(0);
	}
	return list.items[index];
}

std::size_t constantIndex(const Value& value, const Location& location) {
	if (!isKnown(value)) {
		fail(location, "an index must be known when the scene loads");
		return 0;
	}
	if (value.number < 0 || value.number != std::floor(value.number)) {
		fail(location, "an index is a whole number");
		return 0;
	}
	return std::size_t(value.number);
}

Value swizzle(const Value& value, const std::string& members, const Location& location) {
	std::vector<Value> items;
	items.reserve(members.size());
	for (const char member : members) {
		const std::size_t index = std::string_view("xyzw").find(member);
		if (index == std::string::npos) {
			fail(location, "unknown member '" + members + "'");
			return numberValue(0);
		}
		items.push_back(listItem(value, index, location));
	}
	return items.size() == 1 ? std::move(items[0]) : listValue(std::move(items));
}

Value fieldOf(const Value& record, const std::string& name, const Location& location) {
	const std::vector<std::string>& fields = recordFields(record);
	const auto found                       = std::find(fields.begin(), fields.end(), name);
	if (found == fields.end()) {
		fail(location, "the record has no field '" + name + "'");
		return numberValue(0);
	}
	return record.items[std::size_t(found - fields.begin())];
}

static double srgbToLinear(double c) {
	return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

Value colourValue(const std::string& hex) {
	std::vector<Value> items;
	for (std::size_t i = 0; i < 3; ++i) {
		const double channel = double(std::stoi(hex.substr(2 * i, 2), nullptr, 16)) / 255.0;
		items.push_back(numberValue(srgbToLinear(channel)));
	}
	return listValue(std::move(items));
}

static void printItems(std::ostringstream& out, const Value& value) {
	for (std::size_t i = 0; i < value.items.size(); ++i) {
		out << (i > 0 ? ", " : "");
		if (value.kind == ValueKind::Record) {
			out << recordFields(value)[i] << " = ";
		}
		printValue(out, value.items[i]);
	}
}

void printValue(std::ostringstream& out, const Value& value) {
	const bool record = value.kind == ValueKind::Record;
	if (value.kind == ValueKind::Number) {
		out << value.number;
		return;
	}
	if (value.kind == ValueKind::Word) {
		out << wordOf(value);
		return;
	}
	if (value.kind != ValueKind::List && !record) {
		out << '(' << kindName(value.kind) << ')';
		return;
	}
	out << (record ? '{' : '[');
	printItems(out, value);
	out << (record ? '}' : ']');
}

std::uint64_t textKey(std::uint64_t key, const std::string& text) {
	return mixedKey(key, std::hash<std::string> {}(text));
}

static std::uint64_t patternKey(const Pattern& pattern) {
	std::uint64_t key = textKey(std::uint64_t(pattern.world), pattern.function->text);
	key               = mixedKey(mixedKey(key, std::uint64_t(pattern.function->location.line)), std::uint64_t(pattern.function->location.column));
	for (const Value& argument : pattern.arguments) {
		key = mixedKey(key, valueKey(argument));
	}
	for (const Value& stop : pattern.stops) {
		key = mixedKey(key, valueKey(stop));
	}
	return key;
}

static std::uint64_t fieldsKey(std::uint64_t key, const Value& value) {
	if (!isRecord(value)) {
		return key;
	}
	for (const std::string& field : recordFields(value)) {
		key = textKey(key, field);
	}
	return key;
}

std::uint64_t valueKey(const Value& value) {
	std::uint64_t key = mixedKey(std::uint64_t(value.kind), std::bit_cast<std::uint64_t>(value.number));
	key               = textKey(mixedKey(mixedKey(mixedKey(key, std::uint64_t(value.slot)), value.material), value.coat), wordOf(value));
	key               = value.kind == ValueKind::Pattern ? mixedKey(key, patternKey(valuePattern(value))) : key;
	key               = fieldsKey(key, value);
	key               = value.kind == ValueKind::Network ? mixedKey(key, valueNetwork(value).key) : key;
	for (const Value& item : value.items) {
		key = mixedKey(key, valueKey(item));
	}
	return key;
}

std::map<std::string, std::uint64_t> bindingKeys(const Scope& scope) {
	std::map<std::string, std::uint64_t> keys;
	for (const auto& [name, value] : scope) {
		keys[name] = valueKey(value);
	}
	return keys;
}

}
