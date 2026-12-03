// Minimal, surgical editing of RDR2's Settings\system.xml.
//
// The file is never re-serialised: only the text of a value is replaced, so
// every element the game wrote (including ones this addon does not know about)
// survives byte for byte. RDR2 stores settings in two shapes:
//
//     <shadowQuality>kSettingLevel_Ultra</shadowQuality>     (Form::Text)
//     <anisotropicFiltering value="4" />                     (Form::ValueAttr)
//
// The shape is taken from the existing file, never invented, and an element
// that is missing is reported instead of added, so a game update that renames
// or removes a setting cannot make us write a file the game rejects.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rdr2max::settings_xml
{
	enum class Form { Text, ValueAttr };

	struct Element
	{
		Form form;
		std::string value;
		size_t value_pos; // byte offset of the value text inside the document
		size_t value_len;
	};

	enum class FindStatus { Found, Missing, Ambiguous, Malformed };

	struct FindResult
	{
		FindStatus status;
		Element element;
	};

	// Returns the revision for a complete, recognized RDR2 document. Zero
	// means the game should retain ownership until its schema is verified.
	unsigned supported_revision(const std::string &xml);

	FindResult find(const std::string &xml, std::string_view name);

	// Profile values may only use characters that appear in real settings
	// values. This keeps a hand-edited profile from injecting markup.
	bool is_safe_value(std::string_view value);
	bool is_safe_name(std::string_view name);

	struct ProfileEntry
	{
		std::string name;
		std::string value;
	};

	// Parses "name = value" lines. '#' and ';' start comments. Invalid lines are
	// skipped and described in `errors`.
	std::vector<ProfileEntry> parse_profile(std::string_view text, std::vector<std::string> &errors);

	struct ApplyResult
	{
		int changed = 0;
		std::vector<std::string> changed_entries; // "name: old -> new", one per change
		std::vector<std::string> problems; // human readable, one per skipped entry
	};

	// Sets every profile entry that exists exactly once in `xml`.
	ApplyResult apply(std::string &xml, const std::vector<ProfileEntry> &profile);

	// Reads the current value of each entry's name from `xml` (used to capture
	// the user's in-game choices as their new profile). Entries that cannot be
	// read keep their old value and are listed in `problems`.
	std::vector<ProfileEntry> capture(const std::string &xml, const std::vector<ProfileEntry> &names, std::vector<std::string> &problems);

	// The editable profile followed by the fixed entries, minus profile
	// entries that a fixed entry also sets (the fixed value wins, and each
	// setting is written once). Names of dropped profile entries go to
	// `overridden`.
	std::vector<ProfileEntry> merge_fixed(const std::vector<ProfileEntry> &profile, const std::vector<ProfileEntry> &fixed, std::vector<std::string> &overridden);

	// `base` with each `overrides` entry laid on top: a name already in `base`
	// gets the override's value in place, a new name is appended. Used for the
	// Optimized graphics preset over the editable profile (1.5.18).
	std::vector<ProfileEntry> overlay(const std::vector<ProfileEntry> &base, const std::vector<ProfileEntry> &overrides);

	std::string serialize_profile(const std::vector<ProfileEntry> &profile, std::string_view header_comment);

	// RDR2's renderer selection lives in <API>.
	inline constexpr std::string_view kApiElement = "API";
	inline constexpr std::string_view kApiVulkan = "kSettingAPI_Vulkan";
	inline constexpr std::string_view kApiDx12 = "kSettingAPI_DX12";
}
