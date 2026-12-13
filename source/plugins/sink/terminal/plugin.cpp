#include "plugins/sink/terminal/plugin.h"

#include "core/render.h"
#include "shared/image.h"

#include <cstdio>
#include <string>
#include <unistd.h>
#include <vector>

namespace kodanuki {

static std::string colourText(const unsigned char* bytes, int layer) {
	return "\x1b[" + std::to_string(layer) + ";2;" + std::to_string(bytes[0]) + ";" + std::to_string(bytes[1]) + ";" + std::to_string(bytes[2]) + "m";
}

static std::string cellText(const Image& image, const std::vector<unsigned char>& bytes, std::size_t upper) {
	const std::size_t lower     = upper + std::size_t(image.width) * 3;
	const unsigned char black[] = { 0, 0, 0 };
	return colourText(&bytes[upper], 38) + colourText(lower < bytes.size() ? &bytes[lower] : black, 48) + "\xe2\x96\x80";
}

std::string terminalText(const Image& image, const Grade& grade) {
	const std::vector<unsigned char> bytes = gradedBytes(image, grade);
	std::string text;
	for (int y = 0; y < image.height; y += 2) {
		for (int x = 0; x < image.width; ++x) {
			text += cellText(image, bytes, (std::size_t(y) * std::size_t(image.width) + std::size_t(x)) * 3);
		}
		text += "\x1b[0m\n";
	}
	return text;
}

static std::string overText(const Image& shown) {
	return "\r\x1b[" + std::to_string((shown.height + 1) / 2) + "A";
}

static void terminalDelivered(Renderer& renderer, const Image& shown) {
	const std::string text = (renderer.frame.index > 0 ? overText(shown) : "") + terminalText(shown, renderer.file.shot.grade);
	if (isatty(STDERR_FILENO)) {
		std::fputs("\r\x1b[K", stderr);
	}
	std::fwrite(text.data(), 1, text.size(), stdout);
	std::fflush(stdout);
}

Plugin sinkTerminalPlugin() {
	Hooks hooks        = noHooks();
	hooks.deliverFrame = terminalDelivered;
	return Plugin {
		.name   = "sink/terminal",
		.point  = Point::Sink,
		.effect = Effect::Exact,
		.hooks  = hooks,
		.reads  = Reads::Nothing,
		.after  = {},
	};
}

} // namespace kodanuki
