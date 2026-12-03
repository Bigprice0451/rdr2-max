#include "pattern.hpp"

namespace rdr2max::pattern
{
	static int hex_digit(char c)
	{
		if (c >= '0' && c <= '9') return c - '0';
		if (c >= 'a' && c <= 'f') return c - 'a' + 10;
		if (c >= 'A' && c <= 'F') return c - 'A' + 10;
		return -1;
	}

	std::optional<Pattern> parse(std::string_view text)
	{
		Pattern result;
		size_t i = 0;
		while (i < text.size())
		{
			if (text[i] == ' ')
			{
				++i;
				continue;
			}

			size_t end = text.find(' ', i);
			if (end == std::string_view::npos)
				end = text.size();
			const std::string_view token = text.substr(i, end - i);
			i = end;

			if (token == "?" || token == "??")
			{
				result.bytes.push_back(0);
				result.must_match.push_back(false);
				continue;
			}
			if (token.size() != 2)
				return std::nullopt;

			const int hi = hex_digit(token[0]);
			const int lo = hex_digit(token[1]);
			if (hi < 0 || lo < 0)
				return std::nullopt;

			result.bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
			result.must_match.push_back(true);
		}

		if (result.bytes.empty())
			return std::nullopt;
		return result;
	}

	void find_all(const uint8_t *data, size_t size, const Pattern &pattern, std::vector<size_t> &out, size_t max_matches)
	{
		const size_t length = pattern.bytes.size();
		if (data == nullptr || length == 0 || size < length)
			return;

		for (size_t offset = 0; offset + length <= size && out.size() < max_matches; ++offset)
		{
			bool match = true;
			for (size_t k = 0; k < length; ++k)
			{
				if (pattern.must_match[k] && data[offset + k] != pattern.bytes[k])
				{
					match = false;
					break;
				}
			}
			if (match)
				out.push_back(offset);
		}
	}
}
