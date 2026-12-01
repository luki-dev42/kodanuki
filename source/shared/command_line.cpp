#include "shared/command_line.h"

#include <string>
#include <vector>

namespace kodanuki {

std::vector<char*> wordValues(std::vector<std::string>& words) {
	std::vector<char*> values;
	for (std::string& word : words) {
		values.push_back(word.data());
	}
	return values;
}

}
