#include "syntax/failure.h"

#include <string>

namespace kodanuki {

thread_local std::string firstFailure;

void fail(const Location& location, const std::string& message) {
	if (!firstFailure.empty()) {
		return;
	}
	const std::string file = location.file ? *location.file : "?";
	firstFailure           = file + ":" + std::to_string(location.line) + ":" + std::to_string(location.column) + ": " + message;
}

bool failed() {
	return !firstFailure.empty();
}

std::string takenFailure() {
	const std::string taken = firstFailure;
	firstFailure.clear();
	return taken;
}

}
