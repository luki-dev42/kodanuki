#pragma once

#include "syntax/parser.h"

#include <cstdint>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace kodanuki {

struct Network;

/**
 * What kind of thing a value of the scene language is.
 */
enum class ValueKind : std::uint8_t {
	/**
	 * A number, known when the scene loads or held in a register of the
	 * function being compiled.
	 */
	Number,
	/**
	 * A list of values of one kind; a list of numbers is a vector.
	 */
	List,
	/**
	 * A record of named fields, each a value of any kind.
	 */
	Record,
	/**
	 * A material, as an index into the scene's materials.
	 */
	Material,
	/**
	 * A coat, as an index into the scene's coats.
	 */
	Coat,
	/**
	 * A call of a surface, to be emitted as a shape or read as a
	 * pattern.
	 */
	Pattern,
	/**
	 * A bare name such as an axis or a setting's word.
	 */
	Word,
	/**
	 * A network of lines with its spatial index, made once when the
	 * scene loads and shared read-only by every copy.
	 */
	Network,
};

/**
 * A value of the scene language while a file runs.
 */
struct Value {
	/**
	 * What kind of value it is; only the fields of that kind are read.
	 */
	ValueKind kind;
	/**
	 * The register of the function being compiled that holds the number,
	 * or -1 where the number is known.
	 */
	std::int32_t slot;
	/**
	 * The material, as an index into the scene's materials.
	 */
	std::uint32_t material;
	/**
	 * The coat, as an index into the scene's coats.
	 */
	std::uint32_t coat;
	/**
	 * The number, where it is known when the scene loads.
	 */
	double number;
	/**
	 * The elements of a list, or the field values of a record in the
	 * order of its field names.
	 */
	std::vector<Value> items;
	/**
	 * What a record, a pattern or a network holds besides its items, by
	 * kind, shared by every copy and never changed: a record's field
	 * names, sorted, one per item (a std::vector<std::string>,
	 * recordFields()), so a record copies as cheaply as a list; the
	 * pattern (valuePattern()); the network (valueNetwork()). Null for
	 * every other kind.
	 */
	std::shared_ptr<const void> shared;
	/**
	 * The word, as written in the parsed statements, which outlive every
	 * value; null for every other kind.
	 */
	const std::string* word;
};

/**
 * A call of a surface kept to be compiled later: as a shape's leaf, a
 * ramp's pattern or a coat's mask.
 */
struct Pattern {
	/**
	 * The surface's definition.
	 */
	const Statement* function;
	/**
	 * The arguments it was called with.
	 */
	std::vector<Value> arguments;
	/**
	 * Where it was called, for errors.
	 */
	Location location;
	/**
	 * Whether it is read in world space rather than the painted shape's.
	 */
	bool world;
	/**
	 * The colours of a ramp over it, empty for a plain call.
	 */
	std::vector<Value> stops;
};

/**
 * The bindings of one block, by name.
 */
using Scope = std::unordered_map<std::string, Value>;

/**
 * Return a value of a kind with every field empty: no register, the
 * number 0, material and coat 0, no items, nothing shared and no word.
 *
 * @param kind The kind.
 */
Value valueOfKind(ValueKind kind);

/**
 * Return a list of values.
 *
 * @param items The elements.
 */
Value listValue(std::vector<Value> items);

/**
 * Return a record of named fields, its fields sorted by name.
 *
 * The names are distinct; a record built by a built-in is made so.
 *
 * @param names The field names.
 * @param items The field values, one per name.
 */
Value recordValue(const std::vector<std::string>& names, const std::vector<Value>& items);

/**
 * Return a network as a value.
 *
 * @param network The network.
 */
Value networkValue(std::shared_ptr<const Network> network);

/**
 * Return the field names of a record, sorted, one per item.
 *
 * @param record The record.
 */
const std::vector<std::string>& recordFields(const Value& record);

/**
 * Return the pattern of a value of the kind Pattern.
 *
 * @param value The value.
 */
const Pattern& valuePattern(const Value& value);

/**
 * Return the network of a value of the kind Network.
 *
 * @param value The value.
 */
const Network& valueNetwork(const Value& value);

/**
 * Return the word of a value, empty for a value that is not a word.
 *
 * @param value The value.
 */
const std::string& wordOf(const Value& value);

/**
 * Return a number known when the scene loads.
 *
 * @param number The number.
 */
Value numberValue(double number);

/**
 * Return the known number 0, made once, for an operand a step leaves
 * unused.
 */
const Value& zeroValue();

/**
 * Return a pattern as a value.
 *
 * @param pattern The pattern.
 */
Value patternValue(const Pattern& pattern);

/**
 * Return whether a value is a number known when the scene loads.
 *
 * @param value The value.
 */
bool isKnown(const Value& value);

/**
 * Return whether a value is a record.
 *
 * @param value The value.
 */
bool isRecord(const Value& value);

/**
 * Return whether two values share their field names: the same shared
 * names, or two records whose field names are equal.
 *
 * @param a The first value.
 * @param b The second value.
 */
bool sameFields(const Value& a, const Value& b);

/**
 * Return whether two values are the same: of one kind, with the same
 * register, number, material, coat, word and field names, and the same
 * items.
 *
 * @param a The first value.
 * @param b The second value.
 */
bool sameValue(const Value& a, const Value& b);

/**
 * Return the name of a kind of value for errors, as `a number`.
 *
 * @param kind The kind.
 */
const char* kindName(ValueKind kind);

/**
 * Fail unless a value is a number, known or in a register; an unbound
 * word fails as an unknown name.
 *
 * @param value The value.
 * @param location Where it stands, for errors.
 */
void expectNumber(const Value& value, const Location& location);

/**
 * Return an element of a list, failing where the value is no list or the
 * index lies outside it.
 *
 * @param list The list.
 * @param index The index, from 0.
 * @param location Where it stands, for errors.
 */
Value listItem(const Value& list, std::size_t index, const Location& location);

/**
 * Return an index known when the scene loads, failing unless it is a
 * whole number of 0 or more.
 *
 * @param value The index.
 * @param location Where it stands, for errors.
 */
std::size_t constantIndex(const Value& value, const Location& location);

/**
 * Return the members of a vector a swizzle names, as `v.xy` reads them:
 * a number for one member, a list for more.
 *
 * @param value The vector.
 * @param members The members, each x, y, z or w.
 * @param location Where it stands, for errors.
 */
Value swizzle(const Value& value, const std::string& members, const Location& location);

/**
 * Return the field of a record of a name, failing where it has none.
 *
 * @param record The record.
 * @param name The field's name.
 * @param location Where it stands, for errors.
 */
Value fieldOf(const Value& record, const std::string& name, const Location& location);

/**
 * Return the linear colour of an sRGB hex colour, as a list of three
 * numbers.
 *
 * @param hex The six hex digits, as written after `#`.
 */
Value colourValue(const std::string& hex);

/**
 * Write a value as `print` shows it.
 *
 * A number or a word is written as it is, a list in brackets, a record
 * in braces with its field names, and any other kind by its kind's name.
 *
 * @param out Where it is written (rule 46).
 * @param value The value.
 */
void printValue(std::ostringstream& out, const Value& value);

/**
 * Return a key mixed with a key of a text.
 *
 * @param key The key so far.
 * @param text The text.
 */
std::uint64_t textKey(std::uint64_t key, const std::string& text);

/**
 * Return a key of a value, the same for the same value at every load.
 *
 * The key mixes its kind, number, register, material, coat, word, field
 * names, pattern or network, and its items.
 *
 * @param value The value.
 */
std::uint64_t valueKey(const Value& value);

/**
 * Return a key of each binding of a scope (valueKey()), by its name.
 *
 * @param scope The bindings.
 */
std::map<std::string, std::uint64_t> bindingKeys(const Scope& scope);

}
