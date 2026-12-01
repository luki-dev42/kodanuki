#include "viewer/watch.h"

#include <system_error>

namespace kodanuki::viewer {

constexpr std::chrono::milliseconds watchInterval { 500 };

Watch startedWatch(const std::string& path, std::chrono::steady_clock::time_point now) {
	std::error_code error;
	return Watch {
		.written = std::filesystem::last_write_time(path, error),
		.checked = now,
		.changed = false,
	};
}

Watch watchedOn(const Watch& watch, const std::string& path, std::chrono::steady_clock::time_point now) {
	if (now - watch.checked < watchInterval) {
		return Watch {
			.written = watch.written,
			.checked = watch.checked,
			.changed = false,
		};
	}
	std::error_code error;
	const std::filesystem::file_time_type written = std::filesystem::last_write_time(path, error);
	return Watch {
		.written = error ? watch.written : written,
		.checked = now,
		.changed = !error && written != watch.written,
	};
}

}
