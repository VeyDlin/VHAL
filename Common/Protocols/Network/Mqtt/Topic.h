#pragma once
// The MQTT topic rules: a Topic Name, which a PUBLISH carries and which has no wildcards, and a Topic Filter, which a SUBSCRIBE
// carries and which may use the single-level wildcard + and, as the last level, the multi-level wildcard #. Matches tells whether
// a Topic Name matches a Topic Filter, for the client's dispatch of incoming messages and for the broker's routing. Both the client
// and the broker use the same code. Shared subscriptions ($share) are MQTT 5.0 and are not handled here. Nothing here allocates.
#include <Protocols/Network/Mqtt/Data.h>
#include <cstddef>
#include <string_view>


namespace Mqtt {


class Topic {
public:
	// A Topic Name is one to 65535 bytes of well-formed UTF-8 with no U+0000, and it has no wildcard (MQTT 3.1.1 section 4.7.1 and
	// 4.7.3, MQTT 5.0 section 4.7.1 and 4.7.3). An empty name is not valid. The levels may be empty, so "/" and "//" are valid.
	static bool IsValidName(std::string_view name) {
		if (name.empty()) {
			return false;
		}

		if (!IsValidString(name)) {
			return false;
		}

		return name.find_first_of("+#") == std::string_view::npos;
	}


	// A Topic Filter is one to 65535 bytes of well-formed UTF-8 with no U+0000 (the same string rules as a Topic Name). Each level
	// may be empty. "+" must be the whole level (MQTT 3.1.1 section 4.7.1.3). "#" must be the whole level and the last one, so it
	// may follow "/" but not be in the middle of a level (MQTT 3.1.1 section 4.7.1.2). The same rules apply in MQTT 5.0 section 4.7.1.
	static bool IsValidFilter(std::string_view filter) {
		if (filter.empty()) {
			return false;
		}

		if (!IsValidString(filter)) {
			return false;
		}

		return HasValidLevels(filter);
	}


	// True when the Topic Name matches the Topic Filter (MQTT 3.1.1 section 4.7, MQTT 5.0 section 4.7). The inputs must already be
	// valid; this function does not check them. Matching is done level by level and character for character, with no normalization
	// (MQTT 3.1.1 section 4.7.3). A filter that starts with a wildcard does not match a name that starts with $ (MQTT 3.1.1 section
	// 4.7.2, MQTT 5.0 section 4.7.2). "sport/#" matches "sport", because # includes the parent level.
	static constexpr bool Matches(std::string_view filter, std::string_view name) {
		if (!name.empty() && name[0] == '$' && !filter.empty() && (filter[0] == '#' || filter[0] == '+')) {
			return false;
		}

		std::size_t filterStart = 0;
		std::size_t nameStart = 0;
		bool nameHasLevel = true;
		while (true) {
			std::size_t filterEnd = filter.find('/', filterStart);
			if (filterEnd == std::string_view::npos) {
				filterEnd = filter.size();
			}

			// Built from data() and not with substr: with -fno-exceptions, substr links __throw_out_of_range_fmt, which links abort.
			// filterStart is at most filterEnd, and filterEnd is at most size(), by the find above.
			std::string_view filterLevel(filter.data() + filterStart, filterEnd - filterStart);
			if (filterLevel == "#") {
				return true;
			}

			if (!nameHasLevel) {
				return false;
			}

			std::size_t nameEnd = name.find('/', nameStart);
			if (nameEnd == std::string_view::npos) {
				nameEnd = name.size();
			}

			std::string_view nameLevel(name.data() + nameStart, nameEnd - nameStart);
			if (filterLevel != "+" && filterLevel != nameLevel) {
				return false;
			}

			bool filterAtEnd = filterEnd == filter.size();
			bool nameAtEnd = nameEnd == name.size();
			if (filterAtEnd) {
				return nameAtEnd;
			}

			filterStart = filterEnd + 1;
			if (nameAtEnd) {
				nameHasLevel = false;
			} else {
				nameStart = nameEnd + 1;
			}
		}
	}


private:
	// Every level that holds a wildcard must be exactly that wildcard, and # must be in the last level.
	static bool HasValidLevels(std::string_view filter) {
		std::size_t levelStart = 0;
		while (true) {
			std::size_t levelEnd = filter.find('/', levelStart);
			bool lastLevel = levelEnd == std::string_view::npos;
			if (lastLevel) {
				levelEnd = filter.size();
			}

			std::string_view level(filter.data() + levelStart, levelEnd - levelStart);
			if (level.find('#') != std::string_view::npos && (level != "#" || !lastLevel)) {
				return false;
			}

			if (level.find('+') != std::string_view::npos && level != "+") {
				return false;
			}

			if (lastLevel) {
				return true;
			}

			levelStart = levelEnd + 1;
		}
	}
};


}
