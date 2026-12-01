#include "shared/command_line.h"
#include "viewer/headless.h"
#include "viewer/options.h"
#include "viewer/window.h"

#include <cstdio>

using namespace kodanuki;
using namespace kodanuki::viewer;

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IOLBF, 0);
	const CommandLine arguments = {
		.count  = argc,
		.values = argv,
	};
	const ViewerOptions options = viewerOptions(arguments);
	if (options.headless) {
		drawHeadless(options);
		return 0;
	}
	viewInWindow(options);
	return 0;
}
