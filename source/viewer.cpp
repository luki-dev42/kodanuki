#include "core/options.h"
#include "viewer/headless.h"
#include "viewer/options.h"
#include "viewer/window.h"

#include <cstdio>

using namespace kodanuki;
using namespace kodanuki::viewer;

int main(int argc, char** argv) {
	const CommandLine arguments = {
		.count  = argc,
		.values = argv,
	};
	const ViewerOptions options = viewerOptions(arguments);
	if (!options.scene.empty()) {
		std::fprintf(stderr, "kodanuki_view: %s: scenes are not drawn yet, only the test pattern\n", options.scene.c_str());
		return 1;
	}
	if (options.headless) {
		drawHeadless(options);
		return 0;
	}
	viewInWindow(options);
	return 0;
}
