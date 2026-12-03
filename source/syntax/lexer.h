#pragma once

#include "syntax/parser.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kodanuki {

/**
 * What kind of token a piece of a scene file is.
 */
enum class TokenKind : std::uint8_t {
	/**
	 * A number, as `1.5e3`.
	 */
	Number,
	/**
	 * A name or a keyword.
	 */
	Name,
	/**
	 * A text in double quotes, as an import's path.
	 */
	String,
	/**
	 * A colour, `#` and six hex digits.
	 */
	Colour,
	/**
	 * An operator or a punctuation mark of one or two characters.
	 */
	Symbol,
	/**
	 * The end of the text, or of what is read after an error.
	 */
	End,
};

/**
 * One token of a scene file.
 */
struct Token {
	/**
	 * What kind of token it is.
	 */
	TokenKind kind;
	/**
	 * The text as written: a colour's digits without `#`, a string's
	 * text without its quotes.
	 */
	std::string text;
	/**
	 * The number of a number token, 0 for every other kind.
	 */
	double number;
	/**
	 * Where it starts.
	 */
	Location location;
};

/**
 * Cut the text of a scene file into tokens, comments and space left
 * out, ending with an End token. After an error (fail()) the tokens end
 * there.
 *
 * @param text The file's text.
 * @param file The file's path, which the tokens' locations point to.
 */
std::vector<Token> tokenize(const std::string& text, const std::string* file);

}
