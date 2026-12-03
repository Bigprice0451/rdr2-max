#include "intro_skip_rules.hpp"

#include <cctype>
#include <cstring>

namespace rdr2max::intro_skip_rules
{
	std::optional<int32_t> call_slot_displacement(const uint8_t *bytes)
	{
		if (bytes[0] != 0xFF || bytes[1] != 0x15)
			return std::nullopt;
		int32_t displacement = 0;
		std::memcpy(&displacement, bytes + 2, sizeof(displacement));
		return displacement;
	}

	std::optional<std::array<uint8_t, kCallLength>> encode_call(uint64_t from, uint64_t to)
	{
		const int64_t distance = static_cast<int64_t>(to) - static_cast<int64_t>(from + 5);
		if (distance < INT32_MIN || distance > INT32_MAX)
			return std::nullopt;
		const int32_t rel = static_cast<int32_t>(distance);
		std::array<uint8_t, kCallLength> out { 0xE8, 0, 0, 0, 0, 0x90 };
		std::memcpy(out.data() + 1, &rel, sizeof(rel));
		return out;
	}

	std::array<uint8_t, kStubSize> build_stub(uint64_t hook)
	{
		std::array<uint8_t, kStubSize> out {
			0x49, 0x89, 0xF9,             // mov r9, rdi
			0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, // mov rax, imm64
			0xFF, 0xE0 };                 // jmp rax
		std::memcpy(out.data() + 5, &hook, sizeof(hook));
		return out;
	}

	bool looks_like_path(const char *text, size_t max)
	{
		bool separator = false;
		for (size_t i = 0; i < max; ++i)
		{
			const unsigned char c = static_cast<unsigned char>(text[i]);
			if (c == 0)
				return i > 0 && separator;
			if (c < 0x20 || c > 0x7E)
				return false;
			separator |= c == ':' || c == '/' || c == '\\';
		}
		return false;
	}

	namespace
	{
		bool contains_nocase(std::string_view text, std::string_view part)
		{
			if (part.size() > text.size())
				return false;
			for (size_t i = 0; i + part.size() <= text.size(); ++i)
			{
				size_t j = 0;
				while (j < part.size() && std::tolower(static_cast<unsigned char>(text[i + j])) == std::tolower(static_cast<unsigned char>(part[j])))
					++j;
				if (j == part.size())
					return true;
			}
			return false;
		}
	}

	bool is_landing_video(std::string_view path)
	{
		return contains_nocase(path, "launch_standalone");
	}

	bool should_skip(std::string_view path)
	{
		return !path.empty() && !is_landing_video(path) && !contains_nocase(path, "/effects/");
	}
}
