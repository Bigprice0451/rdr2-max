// Byte-signature ("AOB") parsing and scanning.
//
// Platform independent on purpose: the scanner is unit tested on the build
// machine, and the Windows code only feeds it memory it has already copied.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace rdr2max::pattern
{
	struct Pattern
	{
		std::vector<uint8_t> bytes;
		std::vector<bool> must_match; // false = wildcard
	};

	// Parses "C6 05 ? ?? 01". Tokens are separated by spaces; "?" or "??" is a
	// wildcard. Returns nullopt on malformed input or an empty pattern.
	std::optional<Pattern> parse(std::string_view text);

	// Appends the offset of every match in [data, data + size) to `out`,
	// stopping once `out` holds `max_matches` entries.
	void find_all(const uint8_t *data, size_t size, const Pattern &pattern, std::vector<size_t> &out, size_t max_matches);
}
