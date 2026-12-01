#pragma once

#include <chrono>
#include <filesystem>
#include <string>

namespace kodanuki::viewer {

/**
 * The scene file's write time, polled every 500 ms.
 */
struct Watch {
	/**
	 * The write time last seen.
	 */
	std::filesystem::file_time_type written;
	/**
	 * When it was last polled.
	 */
	std::chrono::steady_clock::time_point checked;
	/**
	 * Whether the last poll saw it change.
	 */
	bool changed;
};

/**
 * Return a watch of a file from now; a file that cannot be read gives
 * a time that any later write changes.
 *
 * @param path The file.
 * @param now The time now.
 */
Watch startedWatch(const std::string& path, std::chrono::steady_clock::time_point now);

/**
 * Return the watch after a frame: once 500 ms passed since the last
 * poll, the file's write time is read again, and a time other than the
 * one last seen is a change; a failed read is ignored.
 *
 * @param watch The watch.
 * @param path The file.
 * @param now The time now.
 */
Watch watchedOn(const Watch& watch, const std::string& path, std::chrono::steady_clock::time_point now);

}
