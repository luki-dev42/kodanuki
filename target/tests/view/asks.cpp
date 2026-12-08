#include "view.h"
#include "viewer/builders.h"
#include "viewer/link.h"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace kodanuki::viewer {

constexpr std::uint32_t sharpAsk  = 0x80000000u;
constexpr std::uint32_t manyAsks  = 64;
constexpr std::uint32_t shadowAsk = 1000;

static AskedNodes farAsks(const std::vector<std::uint32_t>& nodes) {
	return AskedNodes {
		.count    = std::uint32_t(nodes.size()),
		.standIns = 0,
		.nodes    = nodes,
		.near     = 0,
	};
}

static int takesUntil(Builders& builders, std::uint32_t node) {
	for (int takes = 1; !builders.queue.empty() || !builders.chased.empty() || !builders.shadowed.empty(); ++takes) {
		if (std::uint32_t(takenItem(builders)) == node) {
			return takes;
		}
	}
	return 0;
}

static void checkShadowAsksServed() {
	Link link {};
	std::vector<std::uint32_t> nodes;
	for (std::uint32_t node = 1; node <= manyAsks; ++node) {
		nodes.push_back(node | sharpAsk);
	}
	nodes.push_back(shadowAsk);
	queueAsks(link, farAsks(nodes));
	const bool sharpFirst = std::uint32_t(takenItem(link.builders)) != shadowAsk;
	const int takes       = takesUntil(link.builders, shadowAsk);
	std::printf("asks: a shadow ask behind %u camera asks is taken at %d\n", manyAsks, takes + 1);
	expect(sharpFirst, "a camera ray's ask is built before a shadow ray's");
	expect(takes > 0 && takes < 8, "a shadow ask is built while camera rays keep asking: within 8 items");
}

void checkAsks() {
	checkShadowAsksServed();
}

}
