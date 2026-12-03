#include "settings_xml.hpp"

namespace rdr2max::settings_xml
{
	static bool is_name_char(char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
	}

	bool is_safe_name(std::string_view name)
	{
		if (name.empty() || name.size() > 64)
			return false;
		for (const char c : name)
			if (!is_name_char(c))
				return false;
		return true;
	}

	bool is_safe_value(std::string_view value)
	{
		if (value.empty() || value.size() > 64)
			return false;
		for (const char c : value)
			if (!is_name_char(c) && c != '.' && c != '-')
				return false;
		return true;
	}

	// Locates "<name" followed by whitespace, '>' or '/', so that "taa" does not
	// match "<taaSomething".
	static std::vector<size_t> find_open_tags(const std::string &xml, std::string_view name)
	{
		std::vector<size_t> hits;
		const std::string needle = "<" + std::string(name);
		size_t pos = 0;
		while ((pos = xml.find(needle, pos)) != std::string::npos)
		{
			const size_t after = pos + needle.size();
			if (after < xml.size())
			{
				const char c = xml[after];
				if (c == '>' || c == ' ' || c == '\t' || c == '/' || c == '\r' || c == '\n')
					hits.push_back(pos);
			}
			pos = after;
		}
		return hits;
	}

	FindResult find(const std::string &xml, std::string_view name)
	{
		FindResult result { FindStatus::Missing, { Form::Text, {}, 0, 0 } };
		if (!is_safe_name(name))
		{
			result.status = FindStatus::Malformed;
			return result;
		}

		const std::vector<size_t> hits = find_open_tags(xml, name);
		if (hits.empty())
			return result;
		if (hits.size() > 1)
		{
			result.status = FindStatus::Ambiguous;
			return result;
		}

		const size_t tag_start = hits[0];
		const size_t tag_end = xml.find('>', tag_start);
		if (tag_end == std::string::npos)
		{
			result.status = FindStatus::Malformed;
			return result;
		}

		const std::string_view tag(xml.data() + tag_start, tag_end - tag_start + 1);
		if (tag.size() >= 2 && tag[tag.size() - 2] == '/')
		{
			// Self-closing: <name value="..." />
			const size_t attr = tag.find("value=\"");
			if (attr == std::string_view::npos)
			{
				result.status = FindStatus::Malformed;
				return result;
			}
			const size_t value_start = tag_start + attr + 7;
			const size_t value_end = xml.find('"', value_start);
			if (value_end == std::string::npos || value_end > tag_end)
			{
				result.status = FindStatus::Malformed;
				return result;
			}
			result.element = { Form::ValueAttr, xml.substr(value_start, value_end - value_start), value_start, value_end - value_start };
		}
		else
		{
			// <name>text</name>
			const std::string close = "</" + std::string(name) + ">";
			const size_t value_start = tag_end + 1;
			const size_t close_pos = xml.find(close, value_start);
			if (close_pos == std::string::npos || xml.find('<', value_start) != close_pos)
			{
				result.status = FindStatus::Malformed; // nested markup is not a plain setting
				return result;
			}
			result.element = { Form::Text, xml.substr(value_start, close_pos - value_start), value_start, close_pos - value_start };
		}

		result.status = FindStatus::Found;
		return result;
	}

	static std::string_view trim(std::string_view s)
	{
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n' || s.front() == '\xEF' || s.front() == '\xBB' || s.front() == '\xBF'))
			s.remove_prefix(1);
		while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
			s.remove_suffix(1);
		return s;
	}

	unsigned supported_revision(const std::string &xml)
	{
		constexpr std::string_view root = "<rage__fwuiSystemSettingsCollection>";
		constexpr std::string_view closing = "</rage__fwuiSystemSettingsCollection>";
		auto document = trim(xml);
		if (document.substr(0, 5) == "<?xml")
		{
			const size_t end = document.find("?>");
			if (end == document.npos) return 0;
			document = trim(document.substr(end + 2));
		}
		if (document.substr(0, root.size()) != root || document.size() < root.size() + closing.size() ||
			document.find(closing) != document.size() - closing.size()) return 0;
		const auto version = find(xml, "version");
		if (version.status != FindStatus::Found || version.element.form != Form::ValueAttr) return 0;
		unsigned revision = 0;
		for (char digit : version.element.value)
		{
			if (digit < '0' || digit > '9' || revision > 37) return 0;
			revision = revision * 10 + static_cast<unsigned>(digit - '0');
		}
		return revision <= 37 ? revision : 0;
	}

	std::vector<ProfileEntry> parse_profile(std::string_view text, std::vector<std::string> &errors)
	{
		std::vector<ProfileEntry> entries;
		size_t line_number = 0;
		while (!text.empty())
		{
			++line_number;
			size_t eol = text.find('\n');
			std::string_view line = text.substr(0, eol);
			text = (eol == std::string_view::npos) ? std::string_view() : text.substr(eol + 1);

			const size_t comment = line.find_first_of("#;");
			if (comment != std::string_view::npos)
				line = line.substr(0, comment);
			line = trim(line);
			if (line.empty() || line.front() == '[')
				continue; // blank, comment or section header

			const size_t eq = line.find('=');
			if (eq == std::string_view::npos)
			{
				errors.push_back("line " + std::to_string(line_number) + ": expected 'name = value'");
				continue;
			}

			const std::string_view name = trim(line.substr(0, eq));
			const std::string_view value = trim(line.substr(eq + 1));
			if (!is_safe_name(name) || !is_safe_value(value))
			{
				errors.push_back("line " + std::to_string(line_number) + ": invalid name or value");
				continue;
			}
			if (name == kApiElement)
			{
				errors.push_back("line " + std::to_string(line_number) + ": 'API' is controlled by the API switch, not the profile");
				continue;
			}

			bool duplicate = false;
			for (ProfileEntry &existing : entries)
			{
				if (existing.name == name)
				{
					existing.value = std::string(value); // last one wins, like an INI
					duplicate = true;
				}
			}
			if (!duplicate)
				entries.push_back({ std::string(name), std::string(value) });
		}
		return entries;
	}

	static const char *describe(FindStatus status)
	{
		switch (status)
		{
		case FindStatus::Missing: return "not in system.xml (renamed or removed by a game update?)";
		case FindStatus::Ambiguous: return "appears more than once in system.xml";
		case FindStatus::Malformed: return "has an unexpected format in system.xml";
		default: return "";
		}
	}

	ApplyResult apply(std::string &xml, const std::vector<ProfileEntry> &profile)
	{
		ApplyResult result;
		for (const ProfileEntry &entry : profile)
		{
			if (!is_safe_value(entry.value))
			{
				result.problems.push_back(entry.name + ": unsafe value skipped");
				continue;
			}

			const FindResult found = find(xml, entry.name);
			if (found.status != FindStatus::Found)
			{
				result.problems.push_back(entry.name + ": " + describe(found.status));
				continue;
			}
			if (found.element.value == entry.value)
				continue;

			result.changed_entries.push_back(entry.name + ": " + found.element.value + " -> " + entry.value);
			xml.replace(found.element.value_pos, found.element.value_len, entry.value);
			++result.changed;
		}
		return result;
	}

	std::vector<ProfileEntry> merge_fixed(const std::vector<ProfileEntry> &profile, const std::vector<ProfileEntry> &fixed, std::vector<std::string> &overridden)
	{
		std::vector<ProfileEntry> merged;
		merged.reserve(profile.size() + fixed.size());
		for (const ProfileEntry &entry : profile)
		{
			bool is_fixed = false;
			for (const ProfileEntry &rule : fixed)
				is_fixed = is_fixed || rule.name == entry.name;
			if (is_fixed)
				overridden.push_back(entry.name);
			else
				merged.push_back(entry);
		}
		merged.insert(merged.end(), fixed.begin(), fixed.end());
		return merged;
	}

	std::vector<ProfileEntry> overlay(const std::vector<ProfileEntry> &base, const std::vector<ProfileEntry> &overrides)
	{
		std::vector<ProfileEntry> result = base;
		for (const ProfileEntry &over : overrides)
		{
			bool found = false;
			for (ProfileEntry &entry : result)
			{
				if (entry.name == over.name)
				{
					entry.value = over.value;
					found = true;
				}
			}
			if (!found)
				result.push_back(over);
		}
		return result;
	}

	std::vector<ProfileEntry> capture(const std::string &xml, const std::vector<ProfileEntry> &names, std::vector<std::string> &problems)
	{
		std::vector<ProfileEntry> captured = names;
		for (ProfileEntry &entry : captured)
		{
			const FindResult found = find(xml, entry.name);
			if (found.status != FindStatus::Found)
			{
				problems.push_back(entry.name + ": " + describe(found.status));
				continue;
			}
			if (!is_safe_value(found.element.value))
			{
				problems.push_back(entry.name + ": current value is not a plain setting, kept the old one");
				continue;
			}
			entry.value = found.element.value;
		}
		return captured;
	}

	std::string serialize_profile(const std::vector<ProfileEntry> &profile, std::string_view header_comment)
	{
		std::string text(header_comment);
		for (const ProfileEntry &entry : profile)
			text += entry.name + " = " + entry.value + "\r\n";
		return text;
	}
}
