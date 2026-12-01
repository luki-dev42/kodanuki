#pragma once

#include <string>
#include <vector>

namespace kodanuki {

/**
 * A program's command line, as main() receives it.
 */
struct CommandLine {
	/**
	 * How many words.
	 */
	int count;
	/**
	 * The words; the first is the program.
	 */
	char** values;
};

/**
 * Return a pointer to each word's characters, in order: the values of
 * a command line made from words a program put together rather than
 * received.
 *
 * The pointers stay valid while the words live and are not changed.
 * A mutable reference, since a command line's words are not const.
 *
 * @param words The words.
 */
std::vector<char*> wordValues(std::vector<std::string>& words);

}
