#include "syntax/lexer.h"

#include "syntax/failure.h"
#include "syntax/parser.h"

#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

namespace kodanuki {

struct Lexer {
	const std::string& text;
	std::size_t at;
	Location location;
};

char peekChar(const Lexer& lexer, std::size_t ahead) {
	const std::size_t index = lexer.at + ahead;
	return index < lexer.text.size() ? lexer.text[index] : '\0';
}

void advance(Lexer& lexer) {
	if (peekChar(lexer, 0) == '\n') {
		lexer.location.line += 1;
		lexer.location.column = 0;
	}
	lexer.location.column += 1;
	lexer.at += 1;
}

void advanceBy(Lexer& lexer, int count) {
	for (int i = 0; i < count; ++i) {
		advance(lexer);
	}
}

bool startsComment(const Lexer& lexer, char second) {
	return peekChar(lexer, 0) == '/' && peekChar(lexer, 1) == second;
}

void skipLineComment(Lexer& lexer) {
	while (peekChar(lexer, 0) != '\n' && peekChar(lexer, 0) != '\0') {
		advance(lexer);
	}
}

void skipBlockComment(Lexer& lexer) {
	const Location start = lexer.location;
	advanceBy(lexer, 2);
	while (!(peekChar(lexer, 0) == '*' && peekChar(lexer, 1) == '/')) {
		if (peekChar(lexer, 0) == '\0') {
			fail(start, "comment never ends");
			return;
		}
		advance(lexer);
	}
	advanceBy(lexer, 2);
}

bool isSpace(char c) {
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

void skipSpace(Lexer& lexer) {
	while (!failed()) {
		if (startsComment(lexer, '/')) {
			skipLineComment(lexer);
			continue;
		}
		if (startsComment(lexer, '*')) {
			skipBlockComment(lexer);
			continue;
		}
		if (!isSpace(peekChar(lexer, 0))) {
			return;
		}
		advance(lexer);
	}
}

bool isDigit(char c) {
	return c >= '0' && c <= '9';
}

bool isNameChar(char c) {
	return isDigit(c) || c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isHex(char c) {
	return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

std::string takeWhile(Lexer& lexer, bool (*keep)(char)) {
	const std::size_t start = lexer.at;
	while (keep(peekChar(lexer, 0))) {
		advance(lexer);
	}
	return lexer.text.substr(start, lexer.at - start);
}

void takeFraction(Lexer& lexer) {
	if (peekChar(lexer, 0) == '.' && isDigit(peekChar(lexer, 1))) {
		advance(lexer);
		takeWhile(lexer, isDigit);
	}
}

void takeExponent(Lexer& lexer) {
	const char e            = peekChar(lexer, 0);
	const char sign         = peekChar(lexer, 1);
	const bool signedDigits = (sign == '+' || sign == '-') && isDigit(peekChar(lexer, 2));
	if ((e == 'e' || e == 'E') && (isDigit(sign) || signedDigits)) {
		advanceBy(lexer, 2);
		takeWhile(lexer, isDigit);
	}
}

Token lexNumber(Lexer& lexer) {
	const Location location = lexer.location;
	const std::size_t start = lexer.at;
	takeWhile(lexer, isDigit);
	takeFraction(lexer);
	takeExponent(lexer);
	const std::string text = lexer.text.substr(start, lexer.at - start);
	return Token {
		.kind     = TokenKind::Number,
		.text     = text,
		.number   = std::stod(text),
		.location = location,
	};
}

Token lexColour(Lexer& lexer) {
	const Location location = lexer.location;
	advance(lexer);
	const std::string digits = takeWhile(lexer, isHex);
	if (digits.size() != 6) {
		fail(location, "a colour is # and six hex digits");
	}
	return Token {
		.kind     = TokenKind::Colour,
		.text     = digits,
		.number   = 0,
		.location = location,
	};
}

Token lexString(Lexer& lexer) {
	const Location location = lexer.location;
	advance(lexer);
	const std::size_t start = lexer.at;
	while (peekChar(lexer, 0) != '"') {
		if (peekChar(lexer, 0) == '\0' || peekChar(lexer, 0) == '\n') {
			fail(location, "string never ends");
			break;
		}
		advance(lexer);
	}
	const std::string text = lexer.text.substr(start, lexer.at - start);
	advance(lexer);
	return Token {
		.kind     = TokenKind::String,
		.text     = text,
		.number   = 0,
		.location = location,
	};
}

std::optional<Token> lexPair(Lexer& lexer) {
	const Location location = lexer.location;
	const std::string pair  = { peekChar(lexer, 0), peekChar(lexer, 1) };
	for (const char* two : { "..", "==", "!=", "<=", ">=", "&&", "||" }) {
		if (pair == two) {
			advanceBy(lexer, 2);
			return Token {
				.kind     = TokenKind::Symbol,
				.text     = pair,
				.number   = 0,
				.location = location,
			};
		}
	}
	return std::nullopt;
}

Token lexSymbol(Lexer& lexer) {
	if (std::optional<Token> pair = lexPair(lexer)) {
		return *pair;
	}
	const Location location = lexer.location;
	const char c            = peekChar(lexer, 0);
	if (std::string("(){}[],;=+-*/<>!.").find(c) == std::string::npos) {
		fail(location, std::string("unexpected character '") + c + "'");
	}
	advance(lexer);
	return Token {
		.kind     = TokenKind::Symbol,
		.text     = std::string(1, c),
		.number   = 0,
		.location = location,
	};
}

Token lexName(Lexer& lexer) {
	const Location location = lexer.location;
	return Token {
		.kind     = TokenKind::Name,
		.text     = takeWhile(lexer, isNameChar),
		.number   = 0,
		.location = location,
	};
}

Token endToken(const Lexer& lexer) {
	return Token {
		.kind     = TokenKind::End,
		.text     = {},
		.number   = 0,
		.location = lexer.location,
	};
}

Token lexToken(Lexer& lexer) {
	const char c = peekChar(lexer, 0);
	if (c == '\0') {
		return endToken(lexer);
	}
	if (isDigit(c)) {
		return lexNumber(lexer);
	}
	if (isNameChar(c)) {
		return lexName(lexer);
	}
	if (c == '#') {
		return lexColour(lexer);
	}
	if (c == '"') {
		return lexString(lexer);
	}
	return lexSymbol(lexer);
}

std::vector<Token> tokenize(const std::string& text, const std::string* file) {
	Lexer lexer = {
		.text     = text,
		.at       = 0,
		.location = Location {
			.file   = file,
			.line   = 1,
			.column = 1,
		},
	};

	std::vector<Token> tokens;
	while (true) {
		skipSpace(lexer);
		tokens.push_back(failed() ? endToken(lexer) : lexToken(lexer));
		if (tokens.back().kind == TokenKind::End) {
			return tokens;
		}
	}
}

}
