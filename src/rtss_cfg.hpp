// Reading and editing RivaTuner Statistics Server (RTSS) profile files.
//
// RTSS keeps one text profile per game in "<RTSS>\Profiles\<exe>.cfg" (the
// defaults are in "Profiles\Global", no extension). They are INI-style:
// "[Section]" headers and "Key=Value" lines. The frame limiter uses
//   Limit=<n> and LimitDenominator=<d>   (cap = n / d FPS)
// which is how other limiter tools edit them too (DynamicFPSLimiter's
// rtss_functions.py writes exactly these keys). Passive waiting is the
// "PassiveWait" key; because its name is not documented by RTSS, the add-on
// only writes it when RTSS's own Global profile contains that key, which
// proves the installed RTSS knows it.
//
// Platform independent so it can be unit tested; the Windows side is in
// rtss_profile.cpp.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace rdr2max::rtss
{
	struct WantedValue
	{
		const char *key;
		const char *value;
		const char *label; // for logs and the overlay
		bool needs_key_in_global; // only enforced when Global proves RTSS knows the key
	};

	inline constexpr int kFpsCap = 120;
	inline constexpr const char *kLimiterSection = "Framerate";
	inline constexpr WantedValue kWanted[] = {
		{ "Limit", "120", "frame limit 120 FPS", false },
		{ "LimitDenominator", "1", "limit denominator 1 (whole FPS)", false },
		{ "PassiveWait", "1", "passive waiting on", true },
	};

	// Value of the first "key=" line (keys are unique in RTSS profiles; the
	// section is not needed to find them). Whitespace around it is trimmed.
	std::optional<std::string> get_value(std::string_view text, std::string_view key);

	// Replaces the value of the first "key=" line. When the key is missing it
	// is added at the end of "[section]" (or a new section at the end of the
	// file). Keeps the file's line ending style. Returns true if `text` changed.
	bool set_value(std::string &text, std::string_view section, std::string_view key, std::string_view value);
}
