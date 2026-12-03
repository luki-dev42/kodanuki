#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * What kind of expression a node of the syntax tree is.
 */
enum class ExpressionKind : std::uint8_t {
	/**
	 * A number written out.
	 */
	Number,
	/**
	 * A colour written as #RRGGBB, its text the six digits.
	 */
	Colour,
	/**
	 * A name, its text the name.
	 */
	Name,
	/**
	 * A list, its items the elements.
	 */
	List,
	/**
	 * A call, its text the name called and its items the arguments.
	 */
	Call,
	/**
	 * An index, its items the list and the index.
	 */
	Index,
	/**
	 * A member such as .x or .xz, its text the member and its item the
	 * list.
	 */
	Member,
	/**
	 * A unary operator, its text the operator and its item the operand.
	 */
	Unary,
	/**
	 * A binary operator, its text the operator and its items the
	 * operands.
	 */
	Binary,
	/**
	 * A list built by loops, `[e for x in a, y in b if c]`: its items
	 * the element, one source per loop, outermost first, and the
	 * condition where its text is `if`; its names the loop variables.
	 */
	Comprehension,
	/**
	 * A record, `{ at = [0, 0, 0], radius = 300 }`: its names the field
	 * names as written and its items their values, one for one.
	 */
	Record,
};

/**
 * The built-in function a call names, known once the file is parsed.
 */
enum class Builtin : std::uint8_t {
	/**
	 * No built-in: a call of a definition, or not a call.
	 */
	None,
	/**
	 * `sqrt`.
	 */
	SquareRoot,
	/**
	 * `abs`.
	 */
	Absolute,
	/**
	 * `floor`.
	 */
	Floor,
	/**
	 * `sin`.
	 */
	Sine,
	/**
	 * `cos`.
	 */
	Cosine,
	/**
	 * `sign`.
	 */
	Sign,
	/**
	 * `atan2`.
	 */
	ArcTangent,
	/**
	 * `pow`.
	 */
	Power,
	/**
	 * `min`.
	 */
	Minimum,
	/**
	 * `max`.
	 */
	Maximum,
	/**
	 * `clamp`.
	 */
	Clamp,
	/**
	 * `mix`.
	 */
	Mix,
	/**
	 * `select`.
	 */
	Select,
	/**
	 * `dot`.
	 */
	Dot,
	/**
	 * `cross`.
	 */
	Cross,
	/**
	 * `length`.
	 */
	Length,
	/**
	 * `normalize`.
	 */
	Normalize,
	/**
	 * `all`.
	 */
	All,
	/**
	 * `any`.
	 */
	Any,
	/**
	 * `count`.
	 */
	Count,
	/**
	 * `append`.
	 */
	Append,
	/**
	 * `join`.
	 */
	Join,
	/**
	 * `linear`.
	 */
	Linear,
	/**
	 * `smooth`.
	 */
	Smooth,
	/**
	 * `hash`.
	 */
	Hash,
	/**
	 * `noise`.
	 */
	Noise,
	/**
	 * `fbm`.
	 */
	FractalNoise,
	/**
	 * `eye`.
	 */
	Eye,
	/**
	 * `eye_band`.
	 */
	EyeBand,
	/**
	 * `network`.
	 */
	Network,
	/**
	 * `nearest`.
	 */
	Nearest,
	/**
	 * `within`.
	 */
	Within,
	/**
	 * `matte`.
	 */
	Matte,
	/**
	 * `plastic`.
	 */
	Plastic,
	/**
	 * `metal`.
	 */
	Metal,
	/**
	 * `glass`.
	 */
	Glass,
	/**
	 * `world`.
	 */
	World,
	/**
	 * `ramp`.
	 */
	Ramp,
	/**
	 * `print`.
	 */
	Print,
};

/**
 * What part a word of the scene language plays.
 */
enum class WordRole : std::uint8_t {
	/**
	 * A keyword that starts a statement, as `let`.
	 */
	Keyword,
	/**
	 * A built-in function (Builtin), as `sqrt`.
	 */
	Builtin,
	/**
	 * A modifier before a statement, as `at`.
	 */
	Modifier,
	/**
	 * What a coat does, as `tint`.
	 */
	Effect,
	/**
	 * Where a coat lies, as `above`.
	 */
	Mask,
	/**
	 * A join of a block's shapes, as `merge`, or `repeat`.
	 */
	Join,
	/**
	 * A block of settings, as `render`.
	 */
	Setting,
};

/**
 * A keyword that starts a statement.
 */
enum class Keyword : std::uint8_t {
	/**
	 * No keyword.
	 */
	None,
	/**
	 * `import`.
	 */
	Import,
	/**
	 * `let`.
	 */
	Let,
	/**
	 * `for`.
	 */
	For,
	/**
	 * `if`.
	 */
	If,
	/**
	 * `return`.
	 */
	Return,
	/**
	 * `surface`.
	 */
	Surface,
	/**
	 * `shape`.
	 */
	Shape,
	/**
	 * `function`.
	 */
	Function,
	/**
	 * `with`, before modifiers and a block.
	 */
	With,
};

/**
 * A modifier, which places, paints or coats the shapes of the statement after it.
 */
enum class ModifierWord : std::uint8_t {
	/**
	 * No modifier: a call of anything else, or not a call.
	 */
	None,
	/**
	 * `at`.
	 */
	At,
	/**
	 * `turn`.
	 */
	Turn,
	/**
	 * `scale`.
	 */
	Scale,
	/**
	 * `paint`.
	 */
	Paint,
	/**
	 * `coat`, which is also a value.
	 */
	Coat,
	/**
	 * `rule`.
	 */
	Rule,
	/**
	 * `group`.
	 */
	Group,
};

/**
 * What a coat does, the first argument of `coat`.
 */
enum class EffectWord : std::uint8_t {
	/**
	 * No effect: a call of anything else, or not a call.
	 */
	None,
	/**
	 * `tint`.
	 */
	Tint,
	/**
	 * `shade`.
	 */
	Shade,
	/**
	 * `rough`.
	 */
	Rough,
	/**
	 * `polish`.
	 */
	Polish,
	/**
	 * `wet`.
	 */
	Wet,
	/**
	 * `glow`.
	 */
	Glow,
	/**
	 * `bump`.
	 */
	Bump,
};

/**
 * Where a coat lies, the second argument of `coat`.
 */
enum class MaskWord : std::uint8_t {
	/**
	 * No mask word: a call of anything else, or not a call.
	 */
	None,
	/**
	 * `above`.
	 */
	Above,
	/**
	 * `below`.
	 */
	Below,
	/**
	 * `facing`.
	 */
	Facing,
	/**
	 * `inside`.
	 */
	Inside,
	/**
	 * `along`.
	 */
	Along,
};

/**
 * How a join statement joins its block's shapes.
 */
enum class JoinWord : std::uint8_t {
	/**
	 * Not a join.
	 */
	None,
	/**
	 * `merge`.
	 */
	Merge,
	/**
	 * `cut`.
	 */
	Cut,
	/**
	 * `clip`.
	 */
	Clip,
	/**
	 * `repeat`.
	 */
	Repeat,
};

/**
 * Which block of settings a setting statement is.
 */
enum class SettingWord : std::uint8_t {
	/**
	 * Not a setting.
	 */
	None,
	/**
	 * `render`.
	 */
	Render,
	/**
	 * `camera`.
	 */
	Camera,
	/**
	 * `grade`.
	 */
	Grade,
	/**
	 * `clip`.
	 */
	Clip,
	/**
	 * `clouds`.
	 */
	Clouds,
	/**
	 * `stars`.
	 */
	Stars,
	/**
	 * `sky`.
	 */
	Sky,
	/**
	 * `light`.
	 */
	Light,
};

/**
 * What kind of statement a node of the syntax tree is.
 */
enum class StatementKind : std::uint8_t {
	/**
	 * An import, its text the path.
	 */
	Import,
	/**
	 * A binding or a change of one, its text the name and its expression
	 * the value.
	 */
	Let,
	/**
	 * A loop, one name and one source expression per level, outermost
	 * first.
	 */
	For,
	/**
	 * A branch, its expression the condition.
	 */
	If,
	/**
	 * A return of a surface or a function, its expression the value.
	 */
	Return,
	/**
	 * A surface's definition, its text the name and its names the
	 * parameters.
	 */
	Surface,
	/**
	 * A shape's definition, its text the name and its names the
	 * parameters.
	 */
	Shape,
	/**
	 * A function's definition, its text the name and its names the
	 * parameters.
	 */
	Function,
	/**
	 * A settings block, its text the block, its word the kind of a sky
	 * or a light, and one name and one expression per field.
	 */
	Setting,
	/**
	 * Modifiers before a statement or a `with` block, its expressions the
	 * modifier calls, outermost first.
	 */
	Place,
	/**
	 * A join (merge, cut or clip, its expression the radius where one is
	 * given) or a repeat (its expression the call with its count and
	 * step), its text the word and its body the block.
	 */
	Join,
	/**
	 * A call of a surface or a shape that emits it, its expression the
	 * call.
	 */
	Call,
	/**
	 * A tiles block, its expression the call with its step and its body
	 * the block each tile runs.
	 */
	Tiles,
};

/**
 * A word of the scene language, as the one table of words holds it
 * (languageWords()).
 */
struct LanguageWord {
	/**
	 * The word as written.
	 */
	std::string text;
	/**
	 * The part it plays; a word may stand in the table once for each part.
	 */
	WordRole role;
	/**
	 * Its value in the enum of its role (Keyword, Builtin, ModifierWord,
	 * EffectWord, MaskWord, JoinWord or SettingWord), never None.
	 */
	std::uint8_t value;
};

/**
 * Where something stands in a scene file.
 */
struct Location {
	/**
	 * The file's path, owned by the evaluator; null before any file.
	 */
	const std::string* file;
	/**
	 * The line, from 1.
	 */
	int line;
	/**
	 * The column, from 1.
	 */
	int column;
};

/**
 * An expression of the syntax tree.
 */
struct Expression {
	/**
	 * What kind it is.
	 */
	ExpressionKind kind;
	/**
	 * Where it stands.
	 */
	Location location;
	/**
	 * The name, the operator or the digits, as its kind says.
	 */
	std::string text;
	/**
	 * The number of a Number.
	 */
	double number;
	/**
	 * The built-in a Call names, Builtin::None for every other
	 * expression.
	 */
	Builtin builtin;
	/**
	 * The modifier a call names, None for any other expression.
	 */
	ModifierWord modifier;
	/**
	 * The coat effect a call names, None for any other expression.
	 */
	EffectWord effect;
	/**
	 * The coat mask a call names, None for any other expression.
	 */
	MaskWord mask;
	/**
	 * The operands, elements or arguments, as its kind says.
	 */
	std::vector<Expression> items;
	/**
	 * A call's argument names matching its items one for one, empty for
	 * a positional argument, a comprehension's loop variables or a
	 * record's field names.
	 */
	std::vector<std::string> names;
};

/**
 * A statement of the syntax tree; each kind reads the fields it says.
 */
struct Statement {
	/**
	 * What kind it is.
	 */
	StatementKind kind;
	/**
	 * Where it stands.
	 */
	Location location;
	/**
	 * The name, path or word, as its kind says.
	 */
	std::string text;
	/**
	 * The kind of a sky or a light block.
	 */
	std::string word;
	/**
	 * How a join statement joins, None for any other statement.
	 */
	JoinWord join;
	/**
	 * Which block a setting statement is, None for any other statement.
	 */
	SettingWord setting;
	/**
	 * The loop variables, parameters or field names, as its kind says.
	 */
	std::vector<std::string> names;
	/**
	 * The expressions, as its kind says.
	 */
	std::vector<Expression> expressions;
	/**
	 * The block the statement holds.
	 */
	std::vector<Statement> body;
};

/**
 * Parse a scene file's text into its statements.
 *
 * @param text The text.
 * @param file The file's path, for locations.
 */
std::vector<Statement> parseSource(const std::string& text, const std::string* file);

/**
 * Return every word of the scene language with the part it plays: the
 * one table the parser and the evaluator read.
 */
const std::vector<LanguageWord>& languageWords();

/**
 * Return the value a word has in the enum of a role, 0 (None) where the
 * word plays no such part.
 *
 * @param text The word.
 * @param role The role.
 */
std::uint8_t wordValue(const std::string& text, WordRole role);

/**
 * Return whether a name is reserved for the language and cannot name a
 * definition: `pi`, a built-in, a modifier, a coat effect or a coat mask.
 *
 * @param name The name.
 */
bool reservedWord(const std::string& name);

/**
 * Return the built-in a call of this name makes, None for any other name.
 *
 * @param name The name.
 */
Builtin builtinOf(const std::string& name);

}
