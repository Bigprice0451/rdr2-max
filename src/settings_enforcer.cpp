#include "settings_enforcer.hpp"
#include "live_quality.hpp"
#include "quality_fields.hpp"
#include "default_profile.hpp"
#include "options.hpp"
#include "settings_xml.hpp"
#include "status.hpp"
#include "win_util.hpp"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

namespace rdr2max::settings
{
	namespace
	{
		constexpr size_t kMaxXmlBytes = 1024 * 1024; // real file is ~5 KB
		constexpr ULONGLONG kStableForMs = 1000;     // let the game finish writing first
		// The game rewrites system.xml only when its settings change, so the
		// file's time is read once a second rather than every worker tick (1.5.10).
		constexpr ULONGLONG kStampCheckIntervalMs = 1000;
		ULONGLONG g_last_stamp_check = 0;

		std::wstring g_xml_path;
		std::wstring g_backup_path;
		std::wstring g_profile_path;
		bool g_started = false;
		bool g_paths_ok = false;

		std::vector<settings_xml::ProfileEntry> g_profile;

		bool optimized_preset()
		{
			return options().graphics_preset.load() == static_cast<int>(GraphicsPreset::Optimized);
		}

		// The editable profile, with the Optimized preset laid over it when
		// that is chosen; settings the preset does not name keep the profile's
		// value. Fixed rules are merged on top by the callers.
		std::vector<settings_xml::ProfileEntry> preset_profile(const std::vector<settings_xml::ProfileEntry> &profile)
		{
			if (!optimized_preset())
				return profile;
			std::vector<std::string> errors; // the built-in text always parses (unit-tested)
			return settings_xml::overlay(profile, settings_xml::parse_profile(kOptimizedProfileBody, errors));
		}

		// Built from the options each time, so ticking ForceTaaOff,
		// ReflectionMSAA2x or ForceExclusiveFullscreen in the overlay takes
		// effect at the next apply.
		std::vector<settings_xml::ProfileEntry> fixed_entries()
		{
			std::vector<std::string> errors; // the built-in text always parses (unit-tested)
			FixedRuleChoices choices;
			choices.taa_off = options().force_taa_off.load();
			// The Optimized preset always has reflection MSAA 2x (owner's rule).
			choices.reflection_msaa_2x = options().reflection_msaa_2x.load() || optimized_preset();
			choices.exclusive_fullscreen = options().exclusive_fullscreen.load();
			choices.renodx_hdr = options().psycho_v.load();
			return settings_xml::parse_profile(fixed_rules(choices), errors);
		}

		std::atomic<Api> g_launch_api { Api::Unknown };
		std::atomic<Api> g_configured_api { Api::Unknown };
		std::atomic<int> g_live_preset { -1 };
		std::atomic<bool> g_apply_requested { false };
		std::atomic<bool> g_capture_requested { false };
		std::atomic<bool> g_restore_requested { false };
		std::atomic<bool> g_has_backup { false };

		win::FileStamp g_seen_stamp;      // last state we acted on
		win::FileStamp g_pending_stamp;   // a change we are waiting to settle
		ULONGLONG g_pending_since = 0;
		std::mutex g_path_mutex;          // guards the path strings for the UI

		Api parse_api(const std::string &xml)
		{
			const auto found = settings_xml::find(xml, settings_xml::kApiElement);
			if (found.status != settings_xml::FindStatus::Found)
				return Api::Unknown;
			if (found.element.value == settings_xml::kApiVulkan) return Api::Vulkan;
			if (found.element.value == settings_xml::kApiDx12) return Api::Dx12;
			return Api::Unknown;
		}

		bool resolve_paths()
		{
			std::wstring xml = options().settings_xml_override;
			if (xml.empty())
			{
				const auto documents = win::known_folder_documents();
				if (!documents)
					return false;
				xml = *documents + L"\\Rockstar Games\\Red Dead Redemption 2\\Settings\\system.xml";
			}

			const std::lock_guard<std::mutex> lock(g_path_mutex);
			g_xml_path = xml;
			g_backup_path = xml + L".rdr2max-backup";
			g_profile_path = win::parent_directory(win::module_path(nullptr)) + L"\\RDR2MaxSettings.ini";
			return true;
		}

		void load_profile()
		{
			std::vector<std::string> errors;
			std::optional<std::string> text = win::read_file(g_profile_path, 64 * 1024);
			if (!text)
			{
				// First run: write the defaults out so the user can see and edit them.
				const std::string defaults = std::string(kDefaultProfileHeader) + kDefaultProfileBody;
				std::wstring error;
				if (!win::write_file_atomic(g_profile_path, defaults, false, error))
					log(LogLevel::Warning, "Max settings: could not create " + win::to_utf8(g_profile_path) + " (" + win::to_utf8(error) + "); using built-in defaults");
				text = defaults;
			}

			g_profile = settings_xml::parse_profile(*text, errors);
			for (const std::string &error : errors)
				log(LogLevel::Warning, "Max settings: RDR2MaxSettings.ini " + error);
			if (g_profile.empty())
			{
				log(LogLevel::Warning, "Max settings: profile is empty or invalid; using built-in defaults");
				g_profile = settings_xml::parse_profile(kDefaultProfileBody, errors);
			}

			std::vector<std::string> overridden;
			settings_xml::merge_fixed(g_profile, fixed_entries(), overridden);
			for (const std::string &name : overridden)
				log(LogLevel::Info, "Max settings: " + name + " in RDR2MaxSettings.ini is ignored; the fixed rules set it");
		}

		std::vector<settings_xml::ProfileEntry> wanted_entries()
		{
			std::vector<settings_xml::ProfileEntry> entries;
			if (options().keep_max_settings.load())
			{
				std::vector<std::string> overridden; // logged once at load
				entries = settings_xml::merge_fixed(preset_profile(g_profile), fixed_entries(), overridden);
			}
			return entries;
		}

		std::string wanted_api_value()
		{
			// RenoDX (Psycho V) only exists for Vulkan.
			if (options().psycho_v.load())
				return std::string(settings_xml::kApiVulkan);
			switch (static_cast<PreferredApi>(options().preferred_api.load()))
			{
			case PreferredApi::Vulkan: return std::string(settings_xml::kApiVulkan);
			case PreferredApi::Dx12: return std::string(settings_xml::kApiDx12);
			default: return {};
			}
		}

		void apply(int live_preset = -1)
		{
			std::optional<std::string> xml = win::read_file(g_xml_path, kMaxXmlBytes);
			if (!xml)
			{
				if (live_preset >= 0) set_status(Feature::LiveQuality, State::Error, "Cannot read system.xml.");
				set_status(Feature::Settings, State::Error, "cannot read " + win::to_utf8(g_xml_path) + " (start the game once so it creates it)");
				return;
			}
			if (!settings_xml::supported_revision(*xml))
			{
				g_seen_stamp = win::stamp(g_xml_path);
				g_has_backup = false;
				const std::string message = "Settings edits paused. system.xml is incomplete or uses an unrecognized schema. RDR2 Max supports revisions through 37.";
				if (live_preset >= 0) set_status(Feature::LiveQuality, State::Warning, message);
				set_status(Feature::Api, State::Warning, message);
				set_status(Feature::Settings, State::Warning, message);
				return;
			}

			const std::string original = *xml;
			auto entries = wanted_entries();
			// A hand-edited Max profile can omit keys. On the explicit return to
			// Max, those keys must not inherit the Optimized values from system.xml.
			if (live_preset == static_cast<int>(GraphicsPreset::Max) && options().keep_max_settings)
			{
				std::vector<std::string> errors;
				const auto defaults = settings_xml::parse_profile(kDefaultProfileBody, errors);
				for (const auto &fallback : defaults)
				{
					const bool switchable = std::any_of(std::begin(quality::fields), std::end(quality::fields),
						[&](const quality::Field &field) { return fallback.name == field.name; });
					if (switchable && std::none_of(entries.begin(), entries.end(),
						[&](const auto &entry) { return entry.name == fallback.name; }))
						entries.push_back(fallback);
				}
			}
			const settings_xml::ApplyResult result = settings_xml::apply(*xml, entries);
			// Every value put back is logged, so the status report shows what the
			// game (or anything else) changed and that it was reverted.
			for (const std::string &change : result.changed_entries)
				log(LogLevel::Info, "Max settings: reverted " + change);

			const std::string api_value = wanted_api_value();
			bool api_ok = true;
			if (!api_value.empty())
			{
				const settings_xml::ApplyResult api_result = settings_xml::apply(*xml, { { std::string(settings_xml::kApiElement), api_value } });
				api_ok = api_result.problems.empty();
				for (const std::string &problem : api_result.problems)
					log(LogLevel::Warning, "Graphics API: " + problem);
			}

			if (live_preset >= 0 && options().keep_max_settings && live_preset == options().graphics_preset.load())
				live_quality::submit(live_preset == static_cast<int>(GraphicsPreset::Optimized), *xml);

			const bool lock = options().lock_settings_file.load() && options().keep_max_settings.load();
			if (*xml != original)
			{
				// Keep the user's own file once, before the first change ever.
				if (!win::file_exists(g_backup_path))
				{
					std::wstring backup_error;
					if (!win::write_file_atomic(g_backup_path, original, false, backup_error))
					{
						set_status(Feature::Settings, State::Error, "could not back up system.xml (" + win::to_utf8(backup_error) + "); not changing it");
						return;
					}
					log(LogLevel::Info, "Max settings: backed up your original system.xml to " + win::to_utf8(g_backup_path));
				}

				std::wstring error;
				if (!win::write_file_atomic(g_xml_path, *xml, lock, error))
				{
					// Usually the game holding the file; the next change/tick retries.
					set_status(Feature::Settings, State::Warning, "could not write system.xml yet (" + win::to_utf8(error) + "); will retry");
					return;
				}
			}
			else
			{
				win::set_read_only(g_xml_path, lock);
			}
			g_has_backup = win::file_exists(g_backup_path);
			g_configured_api = parse_api(*xml);
			g_seen_stamp = win::stamp(g_xml_path);

			set_status(Feature::Api, api_ok ? State::Ok : State::Error, api_ok ? "ok" : "the <API> setting was not found in system.xml");

			std::string summary;
			if (!options().keep_max_settings.load())
				summary = "off (system.xml left as the game writes it)";
			else
				summary = std::to_string(static_cast<long long>(entries.size()) - static_cast<long long>(result.problems.size())) + " settings held (" + (optimized_preset() ? "Optimized preset" : "max profile") + " + fixed rules)" +
					(result.changed ? ", " + std::to_string(result.changed) + " updated in system.xml" : "") +
					(lock ? "; file locked read-only" : "");

			if (!result.problems.empty())
			{
				for (const std::string &problem : result.problems)
					log(LogLevel::Warning, "Max settings: skipped " + problem);
				set_status(Feature::Settings, State::Warning, summary + "; " + std::to_string(result.problems.size()) + " skipped (see ReShade.log)");
			}
			else
			{
				set_status(Feature::Settings, options().keep_max_settings.load() ? State::Ok : State::Off, summary);
			}
		}

		void capture()
		{
			std::optional<std::string> xml = win::read_file(g_xml_path, kMaxXmlBytes);
			if (!xml)
			{
				set_status(Feature::Settings, State::Error, "capture failed: cannot read system.xml");
				return;
			}
			if (!settings_xml::supported_revision(*xml))
			{
				set_status(Feature::Settings, State::Warning, "Capture paused because the settings schema is unrecognized.");
				return;
			}
			std::vector<std::string> problems;
			const auto captured = settings_xml::capture(*xml, g_profile, problems);
			for (const std::string &problem : problems)
				log(LogLevel::Warning, "Max settings: capture " + problem);

			std::wstring error;
			if (!win::write_file_atomic(g_profile_path, settings_xml::serialize_profile(captured, kDefaultProfileHeader), false, error))
			{
				set_status(Feature::Settings, State::Error, "capture failed: " + win::to_utf8(error));
				return;
			}
			g_profile = captured;
			log(LogLevel::Info, "Max settings: captured the current in-game settings into RDR2MaxSettings.ini");
		}

		void restore_backup()
		{
			std::optional<std::string> backup = win::read_file(g_backup_path, kMaxXmlBytes);
			if (!backup)
			{
				set_status(Feature::Settings, State::Error, "no backup to restore");
				return;
			}
			const auto current = win::read_file(g_xml_path, kMaxXmlBytes);
			const unsigned revision = settings_xml::supported_revision(*backup);
			if (!revision || (current && revision != settings_xml::supported_revision(*current))
				|| (!current && win::file_exists(g_xml_path)))
			{
				set_status(Feature::Settings, State::Warning, "Restore paused. The backup and current settings need compatible, matching schema revisions.");
				return;
			}
			std::wstring error;
			if (!win::write_file_atomic(g_xml_path, *backup, false, error))
			{
				set_status(Feature::Settings, State::Error, "restore failed: " + win::to_utf8(error));
				return;
			}
			g_configured_api = parse_api(*backup);
			g_seen_stamp = win::stamp(g_xml_path);
			set_status(Feature::Settings, State::Off, "original system.xml restored; enforcement is off");
		}
	}

	void start()
	{
		if (g_started)
			return;
		g_started = true;

		g_paths_ok = resolve_paths();
		if (!g_paths_ok)
		{
			set_status(Feature::Settings, State::Error, "cannot locate the Documents folder");
			return;
		}

		// The file as it is now is what the game read at launch, before we touch it.
		if (const auto xml = win::read_file(g_xml_path, kMaxXmlBytes))
		{
			g_launch_api = parse_api(*xml);
			g_configured_api = g_launch_api.load();
		}

		load_profile();
		apply();
	}

	void tick()
	{
		if (!g_paths_ok)
		{
			if (g_live_preset.exchange(-1) >= 0)
				set_status(Feature::LiveQuality, State::Error, "Cannot locate system.xml. Check SettingsXmlPath.");
			return;
		}

		if (g_restore_requested.exchange(false))
		{
			restore_backup();
			return;
		}
		if (g_capture_requested.exchange(false))
			capture();

		const int live_preset = g_live_preset.exchange(-1);
		bool run = g_apply_requested.exchange(false) || live_preset >= 0;

		// Re-apply after the game (or anything else) rewrites the file, once the
		// writes have settled.
		const ULONGLONG now = GetTickCount64();
		if (!run && now - g_last_stamp_check < kStampCheckIntervalMs)
			return;
		g_last_stamp_check = now;
		const win::FileStamp current = win::stamp(g_xml_path);
		if (current != g_seen_stamp)
		{
			if (current != g_pending_stamp)
			{
				g_pending_stamp = current;
				g_pending_since = now;
			}
			else if (now - g_pending_since >= kStableForMs)
			{
				run = true;
			}
		}

		if (run)
			apply(live_preset);
	}

	void request_live_preset()
	{
		set_status(Feature::LiveQuality, State::Working, "Preparing selected preset.");
		g_live_preset = options().graphics_preset.load();
	}
	void request_apply() { g_apply_requested = true; }
	void request_capture() { g_capture_requested = true; }
	void request_restore_backup() { g_restore_requested = true; }

	Api launch_api() { return g_launch_api.load(); }
	Api configured_api() { return g_configured_api.load(); }
	bool has_backup() { return g_has_backup.load(); }

	std::string settings_path_utf8()
	{
		const std::lock_guard<std::mutex> lock(g_path_mutex);
		return win::to_utf8(g_xml_path);
	}

	std::string profile_path_utf8()
	{
		const std::lock_guard<std::mutex> lock(g_path_mutex);
		return win::to_utf8(g_profile_path);
	}
}
