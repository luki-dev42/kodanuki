#pragma once

#include "viewer/device.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace kodanuki::viewer {

/**
 * GPU timestamps around each pass of a frame: a query before and after
 * each, read back once the frame is done.
 */
struct Timing {
	/**
	 * Two timestamp queries a pass.
	 */
	VkQueryPool pool;
	/**
	 * Nanoseconds a timestamp tick (the device's timestamp period).
	 */
	double nanosecondsPerTick;
	/**
	 * How many passes a frame has; they run in the same order every
	 * frame.
	 */
	std::uint32_t passes;
};

/**
 * What a headless run measured, written as its JSON report.
 */
struct Report {
	/**
	 * The passes' names, in the order a frame runs them.
	 */
	std::vector<std::string> passes;
	/**
	 * Each frame's GPU time of each pass in milliseconds, frame by frame,
	 * in the passes' order.
	 */
	std::vector<std::vector<double>> passMilliseconds;
	/**
	 * Each frame's wall time on the host in milliseconds, from recording
	 * its commands to its fence.
	 */
	std::vector<double> frameMilliseconds;
	/**
	 * Each frame's asks, those past the asks buffer's capacity among
	 * them, as its last draw left them.
	 */
	std::vector<std::uint32_t> asks;
	/**
	 * Each frame's pixels that showed a node not built yet.
	 */
	std::vector<std::uint32_t> standIns;
	/**
	 * How many refined nodes the tree held at each frame, their finer
	 * nodes not yet folded into their place, as the last maintenance
	 * taken left them.
	 */
	std::vector<std::uint32_t> heldForwards;
	/**
	 * The pixels of a frame.
	 */
	std::uint64_t pixels;
};

/**
 * Return the timestamps for frames of the given number of passes.
 *
 * @param device The device.
 * @param passes How many passes a frame has.
 */
Timing createdTiming(const Device& device, std::uint32_t passes);

/**
 * Destroy the timestamps' query pool.
 *
 * @param device The device.
 * @param timing The timestamps.
 */
void destroyTiming(const Device& device, const Timing& timing);

/**
 * Record the reset of every query, at the start of a frame's commands.
 *
 * @param commands The command buffer.
 * @param timing The timestamps.
 */
void recordTimingReset(VkCommandBuffer commands, const Timing& timing);

/**
 * Record the timestamp before a pass, once the work before it started.
 *
 * @param commands The command buffer.
 * @param timing The timestamps.
 * @param pass The pass's index in the frame.
 */
void recordPassStart(VkCommandBuffer commands, const Timing& timing, std::uint32_t pass);

/**
 * Record the timestamp after a pass, once its work is done.
 *
 * @param commands The command buffer.
 * @param timing The timestamps.
 * @param pass The pass's index in the frame.
 */
void recordPassEnd(VkCommandBuffer commands, const Timing& timing, std::uint32_t pass);

/**
 * Return each pass's GPU time of the frame just waited for, in
 * milliseconds, in the passes' order.
 *
 * @param device The device.
 * @param timing The timestamps.
 */
std::vector<double> passTimes(const Device& device, const Timing& timing);

/**
 * Write a report as JSON: `passes` (each pass's milliseconds, frame by
 * frame), `pixels`, `frame_wall_ms`, and frame by frame `asks`,
 * `stand_in_pixels` and `held_forwards`.
 *
 * A file that cannot be written prints `path:1:1: cannot write` and
 * exits 1.
 *
 * @param report The report.
 * @param path The file.
 */
void writeReport(const Report& report, const std::string& path);

}
