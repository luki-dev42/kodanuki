#include "viewer/timing.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace kodanuki::viewer {

Timing createdTiming(const Device& device, std::uint32_t passes) {
	const VkQueryPoolCreateInfo info = {
		.sType              = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
		.pNext              = nullptr,
		.flags              = 0,
		.queryType          = VK_QUERY_TYPE_TIMESTAMP,
		.queryCount         = 2 * passes,
		.pipelineStatistics = 0,
	};
	VkQueryPool pool = VK_NULL_HANDLE;
	checkedVulkan(vkCreateQueryPool(device.logical, &info, nullptr, &pool), "vkCreateQueryPool");
	return Timing {
		.pool               = pool,
		.nanosecondsPerTick = double(device.properties.limits.timestampPeriod),
		.passes             = passes,
	};
}

void destroyTiming(const Device& device, const Timing& timing) {
	vkDestroyQueryPool(device.logical, timing.pool, nullptr);
}

void recordTimingReset(VkCommandBuffer commands, const Timing& timing) {
	vkCmdResetQueryPool(commands, timing.pool, 0, 2 * timing.passes);
}

void recordPassStart(VkCommandBuffer commands, const Timing& timing, std::uint32_t pass) {
	vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timing.pool, 2 * pass);
}

void recordPassEnd(VkCommandBuffer commands, const Timing& timing, std::uint32_t pass) {
	vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timing.pool, 2 * pass + 1);
}

std::vector<double> passTimes(const Device& device, const Timing& timing) {
	std::vector<std::uint64_t> ticks(2 * timing.passes);
	checkedVulkan(vkGetQueryPoolResults(device.logical, timing.pool, 0, 2 * timing.passes, ticks.size() * sizeof(std::uint64_t), ticks.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT), "vkGetQueryPoolResults");
	std::vector<double> times;
	for (std::uint32_t pass = 0; pass < timing.passes; ++pass) {
		times.push_back(double(ticks[2 * pass + 1] - ticks[2 * pass]) * timing.nanosecondsPerTick * 1e-6);
	}
	return times;
}

static void writeNumbers(std::ofstream& file, const std::vector<double>& numbers) {
	file << "[";
	for (std::size_t i = 0; i < numbers.size(); ++i) {
		file << (i > 0 ? ", " : "") << numbers[i];
	}
	file << "]";
}

static void writeCounts(std::ofstream& file, const std::vector<std::uint32_t>& counts) {
	file << "[";
	for (std::size_t i = 0; i < counts.size(); ++i) {
		file << (i > 0 ? ", " : "") << counts[i];
	}
	file << "]";
}

static std::vector<double> passColumn(const Report& report, std::size_t pass) {
	std::vector<double> column;
	for (const std::vector<double>& frame : report.passMilliseconds) {
		column.push_back(frame[pass]);
	}
	return column;
}

static void writePasses(std::ofstream& file, const Report& report) {
	file << "  \"passes\": {";
	for (std::size_t pass = 0; pass < report.passes.size(); ++pass) {
		file << (pass > 0 ? ", " : "") << "\"" << report.passes[pass] << "\": ";
		writeNumbers(file, passColumn(report, pass));
	}
	file << "},\n";
}

void writeReport(const Report& report, const std::string& path) {
	std::ofstream file(path);
	file.precision(6);
	file << "{\n";
	writePasses(file, report);
	file << "  \"pixels\": " << report.pixels << ",\n";
	file << "  \"frame_wall_ms\": ";
	writeNumbers(file, report.frameMilliseconds);
	file << ",\n  \"asks\": ";
	writeCounts(file, report.asks);
	file << ",\n  \"stand_in_pixels\": ";
	writeCounts(file, report.standIns);
	file << ",\n  \"held_forwards\": ";
	writeCounts(file, report.heldForwards);
	file << "\n}\n";
	if (!file) {
		std::fprintf(stderr, "%s:1:1: cannot write\n", path.c_str());
		std::exit(1);
	}
}

}
