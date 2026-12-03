// Only settings which can differ between the two presets. Offsets refer to
// the game's graphics collection on 1.0.1491.50 (see re/live-quality.md).
#pragma once
#include "settings_xml.hpp"
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rdr2max::quality
{
	enum class Type { Level, Toggle, Index, Slider };
	struct Field { const char *name; unsigned offset; Type type; float minimum = 0, maximum = 0; };
	inline constexpr Field fields[] = {
		{"lightingQuality", 0xdc, Type::Level},
		{"ambientLightingQuality", 0xe0, Type::Level}, {"shadowQuality", 0xb8, Type::Level},
		{"farShadowQuality", 0xbc, Type::Level}, {"ssao", 0xc8, Type::Level},
		{"reflectionQuality", 0xc0, Type::Level}, {"mirrorQuality", 0xc4, Type::Level},
		{"waterQuality", 0xd4, Type::Level}, {"volumetricsQuality", 0xd8, Type::Level},
		{"particleQuality", 0xd0, Type::Level}, {"tessellation", 0xb4, Type::Level},
		{"scatteringVolumeQuality", 0x48, Type::Level}, {"volumetricsRaymarchQuality", 0x4c, Type::Level},
		{"volumetricsLightingQuality", 0x50, Type::Level}, {"volumetricsRaymarchResolutionUnclamped", 0x54, Type::Toggle},
		{"particleLightingQuality", 0x14, Type::Level}, {"shadowSoftShadows", 0x08, Type::Level},
		{"shadowGrassShadows", 0x34, Type::Level}, {"shadowLongShadows", 0x39, Type::Toggle},
		{"ssaoFullScreenEnabled", 0x64, Type::Toggle}, {"waterReflectionQuality", 0x20, Type::Level},
		{"waterSimulationQuality", 0x24, Type::Index, 0, 4}, {"lodScale", 0x94, Type::Slider, 0.75f, 1},
		{"grassLod", 0x98, Type::Slider, 0.5f, 3}, {"treeQuality", 0xa8, Type::Level},
		{"POMQuality", 0x84, Type::Level}, {"decalQuality", 0x60, Type::Level},
		{"furDisplayQuality", 0x2c, Type::Level}, {"reflectionMSAA", 0x90, Type::Index, 0, 3}
	};
	using Values = std::array<uint32_t, std::size(fields)>;

	inline bool encode(const Field &field, const std::string &value, uint32_t &bits)
	{
		if (field.type == Type::Level)
		{
			constexpr std::string_view levels[] = {"kSettingLevel_Low", "kSettingLevel_Medium",
				"kSettingLevel_High", "kSettingLevel_Ultra", "kSettingLevel_Custom", "kSettingLevel_Special"};
			for (unsigned i = 0; i < std::size(levels); ++i)
				if (value == levels[i]) { bits = i; return true; }
			return false;
		}
		if (field.type == Type::Toggle)
		{
			bits = value == "true" ? 1u : 0u;
			return bits || value == "false";
		}
		const char *end = value.data() + value.size();
		if (field.type == Type::Index)
		{
			auto result = std::from_chars(value.data(), end, bits);
			return result.ec == std::errc{} && result.ptr == end && bits <= field.maximum;
		}
		float number = 0;
		auto result = std::from_chars(value.data(), end, number);
		if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(number) ||
			number < field.minimum || number > field.maximum) return false;
		std::memcpy(&bits, &number, sizeof(number));
		return true;
	}

	inline bool from_xml(const std::string &xml, Values &values, std::string &error)
	{
		for (size_t i = 0; i < values.size(); ++i)
		{
			const auto entry = settings_xml::find(xml, fields[i].name);
			if (entry.status != settings_xml::FindStatus::Found || !encode(fields[i], entry.element.value, values[i]))
			{
				error = fields[i].name;
				return false;
			}
		}
		return true;
	}
	inline size_t width(const Field &field) { return field.type == Type::Toggle ? 1 : 4; }
}
