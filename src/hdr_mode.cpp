#include "hdr_mode.hpp"
#include <algorithm>
#include <cmath>

namespace rdr2max::hdr_mode
{
	namespace
	{
		// "RenoDX" or "RenoDX@renodx-rdr2vk.addon64"
		bool names_renodx(const std::string &entry)
		{
			const std::string name = entry.substr(0, entry.find('@'));
			return name == kRenoDxAddonName;
		}
	}

	float ui_nits_in_effect(bool stored, float value)
	{
		if (!stored || !(value == value)) // missing or NaN
			return kUiNitsDefault;
		return std::clamp(value, kUiNitsMin, kUiNitsMax);
	}

	float peak_nits_in_effect(bool stored, float value)
	{
		if (!stored || !std::isfinite(value))
			return kPeakNitsDefault;
		return std::clamp(value, kUiNitsMin, kPeakNitsMax);
	}

	std::optional<float> peak_for_screen(float max_nits)
	{
		// Real HDR screens report a few hundred to a few thousand nits.
		if (!std::isfinite(max_nits) || max_nits < 100.0f || max_nits > kPeakNitsMax)
			return std::nullopt;
		return std::round(max_nits);
	}

	bool injection_plausible(const float *data)
	{
		for (size_t i = 0; i < kInjectionFloats; ++i)
			if (!std::isfinite(data[i]))
				return false;
		const float tone_map = data[kInjectionToneMapType];
		const float tonemapped = data[kInjectionIsTonemapped];
		return (tone_map == 0.0f || tone_map == 1.0f || tone_map == 2.0f) &&
			data[kInjectionPeakNits] >= kUiNitsMin && data[kInjectionPeakNits] <= 10000.0f &&
			data[kInjectionGameNits] >= kUiNitsMin && data[kInjectionGameNits] <= kUiNitsMax &&
			data[kInjectionUiNits] >= kUiNitsMin && data[kInjectionUiNits] <= kUiNitsMax &&
			(tonemapped == 0.0f || tonemapped == 1.0f);
	}

	std::vector<size_t> find_injection(const float *words, size_t count, const InjectionExpect &expect)
	{
		std::vector<size_t> found;
		for (size_t i = 0; i + kInjectionFloats <= count; ++i)
		{
			const float *data = words + i;
			if (data[kInjectionToneMapType] == expect.tone_map_type && data[kInjectionGameNits] == expect.game_nits &&
				data[kInjectionUiNits] == expect.ui_nits && injection_plausible(data))
				found.push_back(i);
		}
		return found;
	}

	std::vector<std::string> split_list(const std::string &joined)
	{
		std::vector<std::string> items;
		size_t start = 0;
		while (start < joined.size())
		{
			const size_t end = std::min(joined.find('\0', start), joined.size());
			if (end > start)
				items.push_back(joined.substr(start, end - start));
			start = end + 1;
		}
		return items;
	}

	std::string join_list(const std::vector<std::string> &items)
	{
		std::string joined;
		for (size_t i = 0; i < items.size(); ++i)
		{
			if (i > 0)
				joined.push_back('\0');
			joined += items[i];
		}
		return joined;
	}

	std::vector<std::string> disabled_addons(const std::vector<std::string> &current, bool psycho_v, std::vector<std::string> &changes)
	{
		std::vector<std::string> result;
		bool had_renodx = false;
		for (const std::string &entry : current)
		{
			if (names_renodx(entry))
			{
				had_renodx = true;
				if (psycho_v)
				{
					changes.push_back("enabled the RenoDX add-on (removed \"" + entry + "\" from DisabledAddons)");
					continue;
				}
			}
			result.push_back(entry);
		}
		if (psycho_v)
		{
			for (const char *builtin : kRecommendedOff)
				if (std::find(result.begin(), result.end(), builtin) == result.end())
				{
					result.push_back(builtin);
					changes.push_back(std::string("disabled ReShade's \"") + builtin + "\" add-on (recommended with RenoDX)");
				}
		}
		else if (!had_renodx)
		{
			result.push_back(kRenoDxAddonName);
			changes.push_back("disabled the RenoDX add-on (game's own HDR)");
		}
		return result;
	}
}
