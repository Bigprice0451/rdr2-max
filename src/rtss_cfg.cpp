#include "rtss_cfg.hpp"
#include <cctype>
#include <cstddef>

namespace rdr2max::rtss
{
	namespace
	{
		struct Line
		{
			size_t begin;   // first character
			size_t end;     // before the line break
			size_t next;    // start of the next line (or text.size())
		};

		Line line_at(std::string_view text, size_t begin)
		{
			size_t end = text.find('\n', begin);
			const size_t next = end == std::string_view::npos ? text.size() : end + 1;
			if (end == std::string_view::npos)
				end = text.size();
			if (end > begin && text[end - 1] == '\r')
				--end;
			return { begin, end, next };
		}

		std::string_view trim(std::string_view s)
		{
			while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
				s.remove_prefix(1);
			while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
				s.remove_suffix(1);
			return s;
		}

		bool iequals(std::string_view a, std::string_view b)
		{
			if (a.size() != b.size())
				return false;
			for (size_t i = 0; i < a.size(); ++i)
				if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
					return false;
			return true;
		}

		// "Key=Value" -> position of the value inside text, if the key matches.
		std::optional<Line> find_key(std::string_view text, std::string_view key)
		{
			for (size_t pos = 0; pos < text.size();)
			{
				const Line line = line_at(text, pos);
				const std::string_view content = text.substr(line.begin, line.end - line.begin);
				const size_t equals = content.find('=');
				if (equals != std::string_view::npos && iequals(trim(content.substr(0, equals)), key))
					return Line { line.begin + equals + 1, line.end, line.next };
				pos = line.next;
			}
			return std::nullopt;
		}

		bool is_section_header(std::string_view content)
		{
			content = trim(content);
			return content.size() >= 2 && content.front() == '[' && content.back() == ']';
		}
	}

	std::optional<std::string> get_value(std::string_view text, std::string_view key)
	{
		const auto value = find_key(text, key);
		if (!value)
			return std::nullopt;
		return std::string(trim(text.substr(value->begin, value->end - value->begin)));
	}

	bool set_value(std::string &text, std::string_view section, std::string_view key, std::string_view value)
	{
		if (const auto existing = find_key(text, key))
		{
			if (trim(std::string_view(text).substr(existing->begin, existing->end - existing->begin)) == value)
				return false;
			text.replace(existing->begin, existing->end - existing->begin, value);
			return true;
		}

		const std::string newline = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
		const std::string entry = std::string(key) + "=" + std::string(value) + newline;

		// Insert after the last line of [section] (before the next header).
		bool in_section = false;
		size_t insert_at = std::string::npos;
		for (size_t pos = 0; pos < text.size();)
		{
			const Line line = line_at(text, pos);
			const std::string_view content = trim(std::string_view(text).substr(line.begin, line.end - line.begin));
			if (is_section_header(content))
			{
				if (in_section)
					break;
				in_section = iequals(content.substr(1, content.size() - 2), section);
			}
			if (in_section && !content.empty())
				insert_at = line.next;
			pos = line.next;
		}

		if (insert_at != std::string::npos)
		{
			// The section's last line may lack a line break (end of file).
			if (insert_at == text.size() && !text.empty() && text.back() != '\n')
			{
				text += newline;
				insert_at = text.size();
			}
			text.insert(insert_at, entry);
			return true;
		}

		if (!text.empty() && text.back() != '\n')
			text += newline;
		if (!text.empty())
			text += newline;
		text += "[" + std::string(section) + "]" + newline + entry;
		return true;
	}
}
