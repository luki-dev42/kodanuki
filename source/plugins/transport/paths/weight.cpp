#include "plugins/transport/paths/weight.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kodanuki {

constexpr double leastCosine = 1e-12;

static double infiniteCount(const Densities& densities) {
	return double(std::isinf(densities.meet)) + double(std::isinf(densities.aim)) + double(std::isinf(densities.join));
}

StrategyCounts sharedAim(const StrategyCounts& counts, std::uint32_t branches) {
	return StrategyCounts {
		.aim  = counts.aim / double(branches),
		.join = counts.join,
	};
}

bool atDepthCap(const VertexCounts& counts, const DepthCaps& caps) {
	return counts.surfaces >= caps.surfaces || counts.collisions >= caps.collisions;
}

double weightOf(const Densities& densities, double own) {
	const double total = densities.meet * densities.meet + densities.aim * densities.aim + densities.join * densities.join;
	if (!(total > 0)) {
		return 0;
	}
	if (total < std::numeric_limits<double>::infinity()) {
		return own * own / total;
	}
	return std::isinf(own) && infiniteCount(densities) == 1 ? 1 : 0;
}

Weighing weighingAtLens(const StrategyCounts& counts, double lensDensity) {
	return Weighing {
		.join   = keptDensity(counts.join / lensDensity),
		.drawn  = 0,
		.relays = false,
		.aimed  = Aimed::Camera,
	};
}

Weighing weighingAtHit(const Weighing& weighing, const HitFactors& factors) {
	const double cosine = std::max(factors.cosine, leastCosine);
	const double spread = factors.distance * factors.distance;
	const bool camera   = weighing.aimed == Aimed::Camera;
	const double joined = factors.joinable ? weighing.join * spread / cosine : 0;
	Weighing carried    = weighing;
	carried.join        = camera ? joined : weighing.join / cosine;
	return carried;
}

float keptDensity(double density) {
	const float kept = float(std::min(density, double(std::numeric_limits<float>::max())));
	return density > 0 && kept == 0 ? std::numeric_limits<float>::min() : kept;
}

static double countedDensity(double density, bool exact) {
	return exact ? 1 : density;
}

Weighing weighingAfterScatter(const Weighing& weighing, const ScatterFactors& factors) {
	const double forward = countedDensity(factors.forward, factors.exact);
	const double reverse = weighing.aimed == Aimed::Camera ? 1 : countedDensity(factors.reverse, factors.exact);
	return Weighing {
		.join   = keptDensity(forward > 0 ? weighing.join * reverse * factors.cosine / forward : 0),
		.drawn  = keptDensity(factors.exact ? 0 : factors.forward),
		.relays = factors.sharp,
		.aimed  = factors.aimed,
	};
}

Densities meetDensities(const MeetEnding& ending) {
	const Weighing& weighing = ending.weighing;
	const double meet        = weighing.drawn > 0 ? weighing.drawn : 1;
	const double emitted     = ending.emission * meet;
	return Densities {
		.meet = meet,
		.aim  = ending.aim * ending.counts.aim,
		.join = weighing.relays ? weighing.join * emitted : 0,
	};
}

Densities aimDensities(const AimEnding& ending) {
	const Weighing& weighing = ending.weighing;
	const bool singular      = !(ending.aim > 0);
	const double reverse     = weighing.aimed == Aimed::Camera ? 1 : ending.reverse;
	const double emitted     = ending.emission * ending.cosine;
	return Densities {
		.meet = singular || ending.capped ? 0 : ending.forward,
		.aim  = (singular ? 1 : ending.aim) * ending.counts.aim,
		.join = ending.sharp ? weighing.join * reverse * emitted : 0,
	};
}

bool meetReadsEmission(const Weighing& weighing) {
	return weighing.relays && weighing.join > 0;
}

bool aimReadsEmission(const Weighing& weighing, bool sharp) {
	return sharp && weighing.join > 0;
}

LightWeighing weighingAtLamp(const LampStart& start, const StrategyCounts& counts) {
	return LightWeighing {
		.meet  = keptDensity(start.singular ? 0 : start.cosine / start.emission),
		.aim   = keptDensity(counts.aim * (start.singular ? 1 : start.cosine) / start.emission),
		.fresh = true,
	};
}

LightWeighing lightWeighingAtHit(const LightWeighing& weighing, const LightHitFactors& factors) {
	const double cosine = std::max(factors.cosine, leastCosine);
	const double aimed  = weighing.fresh ? weighing.aim * factors.aim : weighing.aim;
	return LightWeighing {
		.meet  = keptDensity(weighing.meet / cosine),
		.aim   = keptDensity(aimed / cosine),
		.fresh = weighing.fresh,
	};
}

LightWeighing lightWeighingAfterScatter(const LightWeighing& weighing, const ScatterFactors& factors) {
	const double forward = countedDensity(factors.forward, factors.exact);
	const double reverse = countedDensity(factors.reverse, factors.exact);
	const double turned  = forward > 0 ? factors.cosine / forward : 0;
	return LightWeighing {
		.meet  = keptDensity(weighing.meet * reverse * turned),
		.aim   = keptDensity(weighing.aim * (weighing.fresh ? 1 : reverse) * turned),
		.fresh = false,
	};
}

Densities joinDensities(const JoinEnding& ending) {
	const LightWeighing& weighing = ending.weighing;
	const double eye              = ending.forward * ending.lens;
	return Densities {
		.meet = ending.capped ? 0 : weighing.meet * eye,
		.aim  = weighing.aim * (weighing.fresh ? ending.lens : eye),
		.join = ending.counts.join,
	};
}

}
