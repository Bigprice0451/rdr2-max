// RDR2 Max: ReShade add-on entry point, options, worker thread and overlay.
//
// ABI note: this file must stay the only one that includes reshade.hpp. The
// add-on only uses ReShade's exported C functions (registration, config, log)
// and the ImGui function table (plain function pointers), and it never calls a
// virtual method on a ReShade API object directly: the few it needs (screen
// capture and thumbnail textures for Quick Saves) go through
// reshade_abi.hpp, which calls the vtable slots with MSVC's convention.
// That keeps it independent of the compiler's C++ ABI, so it can be built
// with MinGW as well as MSVC. Keep it that way, and avoid ImGui functions that
// return ImVec2/ImVec4 by value, whose return convention differs between
// those compilers.

// windows.h first: ReShade's headers use __uuidof, which MinGW declares there.
#include <windows.h>
#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>

#include "cpu_affinity.hpp"
#include "display_hdr.hpp"
#include "hdr_mode.hpp"
#include "intro_skip.hpp"
#include "letterbox.hpp"
#include "cloth_rate.hpp"
#include "fullscreen.hpp"
#include "ngx_hook.hpp"
#include "ngx_params.hpp"
#include "options.hpp"
#include "perfect_hunting.hpp"
#include "quick_save.hpp"
#include "quick_save_ui.hpp"
#include "renodx_live.hpp"
#include "rockstar_overlay.hpp"
#include "system_profiles.hpp"
#include "mod_backup.hpp"
#include "settings_enforcer.hpp"
#include "status.hpp"
#include "ui_style.hpp"
#include "win_util.hpp"
#include "windows_hdr.hpp"

#include <atomic>
#include <cmath>
#include <optional>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <string>

extern "C" {
__declspec(dllexport) const char *NAME = "RDR2 Max";
__declspec(dllexport) const char *DESCRIPTION =
	"Red Dead Redemption 2: removes cutscene black bars, keeps graphics settings at max, switches Vulkan/DX12, "
	"supports drop-in DLSS and can force DLAA.";
}

#ifndef RDR2MAX_VERSION
#error "RDR2MAX_VERSION comes from CMakeLists.txt (project VERSION)"
#endif

namespace rdr2max
{
	Options &options()
	{
		static Options instance;
		return instance;
	}
}

using namespace rdr2max;

namespace
{
	constexpr const char *kSection = "RDR2Max";
	std::atomic<bool> g_toast_registered { false }; // render thread, and AddonUninit
	constexpr DWORD kWorkerIntervalMs = 250;

	std::once_flag g_core_once;
	HANDLE g_worker = nullptr;

	// Status report next to RDR2.exe, so a run can be checked afterwards
	// without the game or the overlay open. The previous launch's report is
	// kept as RDR2MaxStatus.previous.txt (the second launch is the one that
	// shows the max settings in effect, so both are worth having).
	constexpr const wchar_t *kReportName = L"RDR2MaxStatus.txt";
	constexpr const wchar_t *kPreviousReportName = L"RDR2MaxStatus.previous.txt";
	constexpr ULONGLONG kReportMinIntervalMs = 1000;
	constexpr ULONGLONG kReportRefreshMs = 10000; // keeps "Last updated" fresh: shows the game was still running

	// ---------------------------------------------------------------- config

	// Quick Save keys in ReShade.ini: virtual-key codes, 0 = none.
	constexpr const char *kQuickSaveKeyNames[quick_save::kMaxKeys] = { "QuickSaveKey1", "QuickSaveKey2", "QuickSaveKey3" };

	bool read_bool(const char *key, bool fallback)
	{
		bool value = fallback;
		reshade::get_config_value(nullptr, kSection, key, value);
		return value;
	}

	int read_int(const char *key, int fallback, int min_value, int max_value)
	{
		int value = fallback;
		reshade::get_config_value(nullptr, kSection, key, value);
		return value < min_value || value > max_value ? fallback : value;
	}

	std::string read_string(const char *key)
	{
		char buffer[1024] = {};
		size_t size = sizeof(buffer);
		if (!reshade::get_config_value(nullptr, kSection, key, buffer, &size))
			return {};
		return std::string(buffer);
	}

	// ReShade's installer points EffectSearchPaths at every shader it
	// downloaded, so its Home tab lists effects the owner never uses
	// (Daltonize, Deband, DisplayDepth, LUT, UIMask...). Pointing it at an
	// empty "Active" subfolder hides them without deleting anything: to use
	// an effect again, copy its .fx file into that folder, with ReShade.fxh and
	// ReShadeUI.fxh (includes are searched in the effect paths). Only the
	// installer's default value is replaced, so a path set by hand is kept;
	// running the ReShade installer again (which resets it) is undone at the
	// next launch. ReShade reads the path when it loads effects, so this
	// applies from the next launch.
	constexpr char kStockEffectPaths[] = ".\\reshade-shaders\\Shaders\\**";
	constexpr char kActiveEffectPaths[] = ".\\reshade-shaders\\Shaders\\Active\\**";

	void hide_stock_effects()
	{
		char buffer[2048] = {};
		size_t size = sizeof(buffer);
		if (!reshade::get_config_value(nullptr, "GENERAL", "EffectSearchPaths", buffer, &size) || std::string(buffer) != kStockEffectPaths)
			return;
		const std::wstring folder = win::parent_directory(win::module_path(nullptr)) + L"\\reshade-shaders\\Shaders\\Active";
		if (!win::directory_exists(folder) && !CreateDirectoryW(folder.c_str(), nullptr))
		{
			log(LogLevel::Warning, "could not create " + win::to_utf8(folder) + "; the stock ReShade effects stay listed");
			return;
		}
		reshade::set_config_value(nullptr, "GENERAL", "EffectSearchPaths", kActiveEffectPaths);
		log(LogLevel::Info, "ReShade effects: hid the stock effects (EffectSearchPaths now " + std::string(kActiveEffectPaths) +
			"; to use one, copy its .fx file plus ReShade.fxh and ReShadeUI.fxh into reshade-shaders\\Shaders\\Active). Applies from the next launch.");
	}

	// HDR mode (hdr_mode.hpp): RenoDX enabled or disabled in ReShade's
	// DisabledAddons list, its tonemapper held on Psycho V, and system.xml's
	// hdr/API values (through the settings enforcer). Runs at load, before
	// RenoDX reads its settings (ReShade loads RDR2Max.addon64 first, in
	// file name order), and when the switch is changed.
	void apply_hdr_mode()
	{
		const bool psycho_v = options().psycho_v.load();
		std::string joined;
		size_t size = 0;
		if (reshade::get_config_value(nullptr, "ADDON", "DisabledAddons", nullptr, &size) && size > 0)
		{
			joined.resize(size);
			reshade::get_config_value(nullptr, "ADDON", "DisabledAddons", joined.data(), &size);
			joined.resize(size);
		}
		std::vector<std::string> changes;
		const std::vector<std::string> wanted = hdr_mode::disabled_addons(hdr_mode::split_list(joined), psycho_v, changes);
		if (!changes.empty())
		{
			const std::string list = hdr_mode::join_list(wanted);
			reshade::set_config_value(nullptr, "ADDON", "DisabledAddons", list.data(), list.size());
			for (const std::string &change : changes)
				log(LogLevel::Info, "HDR mode: " + change + " (applies from the next launch)");
		}
		if (psycho_v)
		{
			int tone_map = -1;
			reshade::get_config_value(nullptr, hdr_mode::kRenoDxPresetSection, hdr_mode::kToneMapKey, tone_map);
			if (tone_map != hdr_mode::kToneMapPsychoV)
			{
				reshade::set_config_value(nullptr, hdr_mode::kRenoDxPresetSection, hdr_mode::kToneMapKey, hdr_mode::kToneMapPsychoV);
				log(LogLevel::Info, "HDR mode: RenoDX tonemapper set to Psycho V (was " + (tone_map < 0 ? std::string("not set") : std::to_string(tone_map)) + ")");
			}
		}
		settings::request_apply(); // system.xml: hdr and (for RenoDX) Vulkan
	}

	// Worker: what the HDR mode looks like in this launch.
	// Windows HDR on/off as the worker last saw it (-1 unknown): the render
	// thread reads this instead of asking the display configuration itself.
	std::atomic<int> g_windows_hdr { -1 };

	void hdr_status_tick()
	{
		static ULONGLONG s_next = 0;
		if (GetTickCount64() < s_next)
			return;
		s_next = GetTickCount64() + 5000;
		const bool loaded = GetModuleHandleW(hdr_mode::kRenoDxFile) != nullptr;
		if (!options().psycho_v.load())
		{
			if (loaded)
				set_status(Feature::Hdr, State::Warning, "game's own HDR chosen; RenoDX is still running until the game is restarted");
			else
				set_status(Feature::Hdr, State::Ok, "game's own HDR (Psycho V off)");
			return;
		}
		const std::wstring renodx_path = win::parent_directory(win::module_path(nullptr)) + L"\\" + hdr_mode::kRenoDxFile;
		const auto windows_hdr = windows_hdr::enabled();
		g_windows_hdr = windows_hdr ? (*windows_hdr ? 1 : 0) : -1;
		if (!win::file_exists(renodx_path))
			set_status(Feature::Hdr, State::Error, "renodx-rdr2vk.addon64 is not in the game folder, so there is no Psycho V");
		else if (settings::launch_api() == settings::Api::Dx12)
			set_status(Feature::Hdr, State::Warning, "running on DirectX 12; RenoDX needs Vulkan, which is set for the next launch");
		else if (!loaded)
			set_status(Feature::Hdr, State::Warning, "RenoDX is not running in this launch; it starts with the next launch");
		else if (windows_hdr && !*windows_hdr)
			set_status(Feature::Hdr, State::Warning, "Psycho V is running, but Windows HDR is off: turn on Settings > Display > Use HDR");
		else
			set_status(Feature::Hdr, State::Ok, "Psycho V (RenoDX HDR) running; the game's own HDR is held off");
	}

	const char *api_config_name(PreferredApi api)
	{
		switch (api)
		{
		case PreferredApi::Vulkan: return "vulkan";
		case PreferredApi::Dx12: return "dx12";
		default: return "unchanged";
		}
	}

	void load_config()
	{
		Options &o = options();
		o.remove_black_bars = read_bool("RemoveBlackBars", true);
		o.force_dlaa = read_bool("ForceDLAA", true);
		o.keep_max_settings = read_bool("KeepMaxSettings", true);
		// GraphicsPreset = max (default) or optimized; anything else -> max.
		o.graphics_preset = static_cast<int>(read_string("GraphicsPreset") == "optimized" ? GraphicsPreset::Optimized : GraphicsPreset::Max);
		o.lock_settings_file = read_bool("LockSettingsFile", true);
		o.block_rockstar_overlay = read_bool("BlockRockstarOverlay", true);
		o.manage_system_profiles = read_bool("ManageNvidiaAndRtss", true);
		o.protect_mod_files = read_bool("ProtectModFiles", true);
		o.force_taa_off = read_bool("ForceTaaOff", false);
		o.reflection_msaa_2x = read_bool("ReflectionMSAA2x", false);
		o.exclusive_fullscreen = read_bool("ForceExclusiveFullscreen", true);
		o.psycho_v = read_bool("PsychoV", true);
		o.match_peak_to_screen = read_bool("MatchPeakToScreen", true);
		o.pin_x3d_ccd = read_bool("PinToX3DCcd", true);
		o.cloth_60hz = read_bool("Cloth60Hz", true);
		o.perfect_hunting = read_bool("PerfectHunting", true);
		o.skip_intro_videos = read_bool("SkipIntroVideos", true);
		o.quick_saves_tab_first = read_bool("QuickSavesTabFirst", false);
		for (int i = 0; i < quick_save::kMaxKeys; ++i)
			o.quick_save_keys[i] = read_int(kQuickSaveKeyNames[i], i == 0 ? VK_F5 : 0, 0, 255);
		o.auto_save = read_bool("AutoSave", false);
		o.auto_save_minutes = read_int("AutoSaveMinutes", 10, quick_save::kMinAutoMinutes, quick_save::kMaxAutoMinutes);
		o.keep_quick = read_int("KeepQuickSaves", static_cast<int>(save_library::kDefaultKeepQuick), 1, 100);
		o.keep_auto = read_int("KeepAutoSaves", static_cast<int>(save_library::kDefaultKeepAuto), 1, 100);

		const std::string api = read_string("PreferredAPI");
		o.preferred_api = static_cast<int>(api == "vulkan" ? PreferredApi::Vulkan : api == "dx12" ? PreferredApi::Dx12 : PreferredApi::Unchanged);

		o.settings_xml_override = win::from_utf8(read_string("SettingsXmlPath"));
		// DLSSPreset = a letter (A-F, J, K) or "game"; missing or invalid -> K.
		const std::string preset = read_string("DLSSPreset");
		if (preset == "game")
			o.dlss_preset = ngx::kPresetDefault;
		else if (const uint32_t value = ngx::preset_from_letter(preset.c_str()); value != ngx::kPresetInvalid)
			o.dlss_preset = value;
		else
			o.dlss_preset = ngx::kPresetK;

		ngx::set_force_dlaa(o.force_dlaa.load());
		ngx::set_forced_preset(o.dlss_preset.load());
	}

	void save_config()
	{
		const Options &o = options();
		reshade::set_config_value(nullptr, kSection, "RemoveBlackBars", o.remove_black_bars.load());
		reshade::set_config_value(nullptr, kSection, "ForceDLAA", o.force_dlaa.load());
		reshade::set_config_value(nullptr, kSection, "KeepMaxSettings", o.keep_max_settings.load());
		reshade::set_config_value(nullptr, kSection, "GraphicsPreset", o.graphics_preset.load() == static_cast<int>(GraphicsPreset::Optimized) ? "optimized" : "max");
		reshade::set_config_value(nullptr, kSection, "LockSettingsFile", o.lock_settings_file.load());
		reshade::set_config_value(nullptr, kSection, "BlockRockstarOverlay", o.block_rockstar_overlay.load());
		reshade::set_config_value(nullptr, kSection, "ManageNvidiaAndRtss", o.manage_system_profiles.load());
		reshade::set_config_value(nullptr, kSection, "ProtectModFiles", o.protect_mod_files.load());
		reshade::set_config_value(nullptr, kSection, "ForceTaaOff", o.force_taa_off.load());
		reshade::set_config_value(nullptr, kSection, "ReflectionMSAA2x", o.reflection_msaa_2x.load());
		reshade::set_config_value(nullptr, kSection, "ForceExclusiveFullscreen", o.exclusive_fullscreen.load());
		reshade::set_config_value(nullptr, kSection, "PsychoV", o.psycho_v.load());
		reshade::set_config_value(nullptr, kSection, "MatchPeakToScreen", o.match_peak_to_screen.load());
		reshade::set_config_value(nullptr, kSection, "PinToX3DCcd", o.pin_x3d_ccd.load());
		reshade::set_config_value(nullptr, kSection, "Cloth60Hz", o.cloth_60hz.load());
		reshade::set_config_value(nullptr, kSection, "PerfectHunting", o.perfect_hunting.load());
		reshade::set_config_value(nullptr, kSection, "SkipIntroVideos", o.skip_intro_videos.load());
		reshade::set_config_value(nullptr, kSection, "QuickSavesTabFirst", o.quick_saves_tab_first.load());
		for (int i = 0; i < quick_save::kMaxKeys; ++i)
			reshade::set_config_value(nullptr, kSection, kQuickSaveKeyNames[i], o.quick_save_keys[i].load());
		reshade::set_config_value(nullptr, kSection, "AutoSave", o.auto_save.load());
		reshade::set_config_value(nullptr, kSection, "AutoSaveMinutes", o.auto_save_minutes.load());
		reshade::set_config_value(nullptr, kSection, "KeepQuickSaves", o.keep_quick.load());
		reshade::set_config_value(nullptr, kSection, "KeepAutoSaves", o.keep_auto.load());
		reshade::set_config_value(nullptr, kSection, "HideStockEffects", read_bool("HideStockEffects", true));
		const uint32_t preset = o.dlss_preset.load();
		const char preset_text[2] = { ngx::preset_letter(preset), '\0' };
		reshade::set_config_value(nullptr, kSection, "DLSSPreset", preset == ngx::kPresetDefault ? "game" : preset_text);
		reshade::set_config_value(nullptr, kSection, "PreferredAPI", api_config_name(static_cast<PreferredApi>(o.preferred_api.load())));
	}

	void log_to_reshade(LogLevel level, const char *message)
	{
		reshade::log::message(static_cast<reshade::log::level>(static_cast<int>(level)), message);
	}

	// ---------------------------------------------------------------- report

	std::wstring g_report_path;
	std::string g_session_started;
	uint64_t g_report_revision = ~0ull;
	ULONGLONG g_report_written_at = 0;
	bool g_report_failed_logged = false;

	const char *api_name(settings::Api api)
	{
		switch (api)
		{
		case settings::Api::Vulkan: return "Vulkan";
		case settings::Api::Dx12: return "DirectX 12";
		default: return "unknown";
		}
	}

	std::string local_timestamp()
	{
		SYSTEMTIME now {};
		GetLocalTime(&now);
		char text[32];
		std::snprintf(text, sizeof(text), "%04u-%02u-%02u %02u:%02u:%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
		return text;
	}

	std::string report_header()
	{
		const Options &o = options();
		// The executable's identity is fixed for the lifetime of the process.
		static const std::string game = [] {
			const auto exe = win::module_path(nullptr);
			const auto version = win::file_version(exe);
			return win::to_utf8(exe) + " (" + (version ? win::format_version(*version) : "version unknown") + ")";
		}();
		std::string header =
			"RDR2 Max " RDR2MAX_VERSION " status report\n"
			"Rewritten while the game runs; the last launch's report is " + win::to_utf8(kPreviousReportName) + ".\n"
			"Session started: " + g_session_started + "\n"
			"Last updated:    " + local_timestamp() + "\n"
			"Game:            " + game + "\n"
			"Running API:     " + api_name(settings::launch_api()) + ", next launch: " + api_name(settings::configured_api()) + "\n"
			"Settings file:   " + settings::settings_path_utf8() + "\n"
			"Options:         RemoveBlackBars=" + (o.remove_black_bars ? "1" : "0") +
			" ForceDLAA=" + (o.force_dlaa ? "1" : "0") +
			" KeepMaxSettings=" + (o.keep_max_settings ? "1" : "0") +
			" GraphicsPreset=" + (o.graphics_preset.load() == static_cast<int>(GraphicsPreset::Optimized) ? "optimized" : "max") +
			" LockSettingsFile=" + (o.lock_settings_file ? "1" : "0") +
			" BlockRockstarOverlay=" + (o.block_rockstar_overlay ? "1" : "0") +
			" ManageNvidiaAndRtss=" + (o.manage_system_profiles ? "1" : "0") +
			" ProtectModFiles=" + (o.protect_mod_files ? "1" : "0") +
			" ForceTaaOff=" + (o.force_taa_off ? "1" : "0") +
			" ReflectionMSAA2x=" + (o.reflection_msaa_2x ? "1" : "0") +
			" ForceExclusiveFullscreen=" + (o.exclusive_fullscreen ? "1" : "0") +
			" PsychoV=" + (o.psycho_v ? "1" : "0") + " MatchPeakToScreen=" + (o.match_peak_to_screen ? "1" : "0") + " PinToX3DCcd=" + (o.pin_x3d_ccd ? "1" : "0") + " Cloth60Hz=" + (o.cloth_60hz ? "1" : "0") + " PerfectHunting=" + (o.perfect_hunting ? "1" : "0") + " SkipIntroVideos=" + (o.skip_intro_videos ? "1" : "0") + " QuickSavesTabFirst=" + (o.quick_saves_tab_first ? "1" : "0") +
			" QuickSaveKeys=" + std::to_string(o.quick_save_keys[0].load()) + "," + std::to_string(o.quick_save_keys[1].load()) + "," +
			std::to_string(o.quick_save_keys[2].load()) +
			" AutoSave=" + (o.auto_save ? "1" : "0") + " AutoSaveMinutes=" + std::to_string(o.auto_save_minutes.load()) +
			" KeepQuickSaves=" + std::to_string(o.keep_quick.load()) + " KeepAutoSaves=" + std::to_string(o.keep_auto.load()) +
			" DLSSPreset=" + (o.dlss_preset.load() == ngx::kPresetDefault ? std::string("game") : std::string(1, ngx::preset_letter(o.dlss_preset.load()))) +
			" PreferredAPI=" + api_config_name(static_cast<PreferredApi>(o.preferred_api.load())) + "\n";
		return header;
	}

	void start_report()
	{
		g_session_started = local_timestamp();
		const std::wstring folder = win::parent_directory(win::module_path(nullptr));
		g_report_path = folder + L"\\" + kReportName;
		if (win::file_exists(g_report_path))
			MoveFileExW(g_report_path.c_str(), (folder + L"\\" + kPreviousReportName).c_str(), MOVEFILE_REPLACE_EXISTING);
	}

	// Rewrites the report when a status or log entry changed (at most once a
	// second), and every 10 seconds regardless, so option changes show up and
	// "Last updated" tells how long the game ran.
	void write_report_if_changed()
	{
		const uint64_t revision = status_revision();
		const ULONGLONG now = GetTickCount64();
		const ULONGLONG since_last = now - g_report_written_at;
		if (since_last < kReportMinIntervalMs || (revision == g_report_revision && since_last < kReportRefreshMs))
			return;

		std::wstring error;
		if (win::write_file_atomic(g_report_path, build_report(report_header()), false, error))
		{
			g_report_revision = revision;
		}
		else if (!g_report_failed_logged)
		{
			// Logged once; the log entry itself bumps the revision, so the
			// next attempt happens a second later anyway.
			g_report_failed_logged = true;
			log(LogLevel::Warning, "could not write " + win::to_utf8(g_report_path) + " (" + win::to_utf8(error) + ")");
		}
		g_report_written_at = now;
	}

	// ---------------------------------------------------------------- worker

	DWORD WINAPI worker_main(LPVOID)
	{
		bool backup_done = false;
		for (;;)
		{
			intro_skip::tick(); // first: it has to be in place before the game opens its first movie
			letterbox::tick();
			cloth_rate::tick();
			settings::tick();
			fullscreen::tick();
			ngx_hook::tick();
			rockstar_overlay::tick();
			system_profiles::tick();
			quick_save::worker_tick();
			perfect_hunting::worker_tick();
			hdr_status_tick();
			cpu_affinity::tick();
			if (!backup_done && options().protect_mod_files.load())
			{
				backup_done = true;
				mod_backup::run_once();
			}
			else if (!backup_done)
				set_status(Feature::FileGuard, State::Off, "off (ProtectModFiles=0)");
			write_report_if_changed();
			Sleep(kWorkerIntervalMs);
		}
	}

	void report_local_dlss()
	{
		const std::wstring path = win::parent_directory(win::module_path(nullptr)) + L"\\nvngx_dlss.dll";
		const auto version = win::file_version(path);
		if (version)
			set_status(Feature::Dlss, State::Ok, "Game-folder nvngx_dlss.dll " + win::format_version(*version));
		else if (win::file_exists(path))
			set_status(Feature::Dlss, State::Warning, "Game-folder nvngx_dlss.dll has no readable file version");
		else
			set_status(Feature::Dlss, State::Warning, "Game-folder nvngx_dlss.dll is missing");
	}

	// Runs once per process. The module is pinned first: driver tables and
	// game code end up pointing into it, so it must never be unloaded, even
	// though ReShade unloads add-ons whenever the game destroys its device.
	void start_core()
	{
		HMODULE self = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
			reinterpret_cast<LPCWSTR>(&start_core), &self);

		start_report();
		log(LogLevel::Info, "RDR2 Max " RDR2MAX_VERSION " loaded");

		rockstar_overlay::start();      // before Social Club can install its keyboard hooks
		ngx_hook::start();              // before anything can load NVIDIA's NGX DLL
		intro_skip::start();            // starts the startup window (the worker installs the hook)
		report_local_dlss();
		settings::start();
		perfect_hunting::start();       // before quick_save::start registers the Script Hook scripts
		quick_save::start(self);
		cpu_affinity::apply_at_startup(); // early: threads made later inherit it
		g_worker = CreateThread(nullptr, 0, &worker_main, nullptr, 0, nullptr);
		// Background bookkeeping only: never take CPU time from the game's
		// own threads (1.5.8). Nothing in the worker is timing-critical.
		if (g_worker)
			SetThreadPriority(g_worker, THREAD_PRIORITY_LOWEST);
		if (g_worker == nullptr)
			log(LogLevel::Error, "could not start the worker thread; only the startup actions ran");
	}

	// ---------------------------------------------------------------- overlay

	using ui::kAccent;
	using ui::kAmber;
	using ui::kGreen;
	using ui::kGrey;
	using ui::kOrange;
	using ui::kRed;

	const ImVec4 &state_color(State state)
	{
		switch (state)
		{
		case State::Ok: return kGreen;
		case State::Working: return kAmber;
		case State::Warning: return kOrange;
		case State::Error: return kRed;
		default: return kGrey;
		}
	}

	void status_badge(Feature feature)
	{
		const StatusEntry entry = get_status(feature);
		ImGui::PushStyleColor(ImGuiCol_Text, state_color(entry.state));
		ImGui::Bullet();
		ImGui::TextUnformatted(state_name(entry.state));
		ImGui::PopStyleColor();
	}

	void status_detail(Feature feature)
	{
		const StatusEntry entry = get_status(feature);
		if (entry.message.empty())
			return;
		ImGui::PushStyleColor(ImGuiCol_Text, entry.state == State::Ok || entry.state == State::Off ? kGrey : state_color(entry.state));
		ImGui::TextWrapped("%s", entry.message.c_str());
		ImGui::PopStyleColor();
	}

	void help_marker(const char *text)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("(?)");
		ImGui::SetItemTooltip("%s", text);
	}

	bool option_checkbox(const char *label, std::atomic<bool> &value, const char *help)
	{
		bool current = value.load();
		const bool changed = ImGui::Checkbox(label, &current);
		if (changed)
		{
			value = current;
			save_config();
		}
		if (help != nullptr)
			help_marker(help);
		return changed;
	}

	void draw_summary()
	{
		ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
		ImGui::TextUnformatted("RDR2 MAX");
		ImGui::PopStyleColor();
		ImGui::SameLine();
		ImGui::TextDisabled("v" RDR2MAX_VERSION "  |  everything is saved automatically");

		if (ImGui::BeginTable("##summary", 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp, ImVec2(0, 0), 0.0f))
		{
			ImGui::TableSetupColumn("feature", ImGuiTableColumnFlags_WidthStretch, 1.0f, 0);
			ImGui::TableSetupColumn("state", ImGuiTableColumnFlags_WidthStretch, 1.0f, 0);
			static constexpr struct { Feature feature; const char *label; } kRows[] = {
				{ Feature::BlackBars, "Cutscene black bars removed" },
				{ Feature::Settings, "Graphics held at max" },
				{ Feature::Cloth, "Cloth physics at 60 Hz" },
				{ Feature::Hunting, "Perfect hunting" },
				{ Feature::IntroSkip, "Intro videos skipped" },
				{ Feature::Dlss, "Game-folder DLSS DLL" },
				{ Feature::Dlaa, "DLAA / DLSS Quality" },
				{ Feature::DlssPreset, "DLSS preset forced" },
				{ Feature::RockstarOverlay, "Rockstar overlay off" },
				{ Feature::NvidiaProfile, "G-SYNC + driver V-Sync" },
				{ Feature::RtssLimit, "RTSS 120 FPS cap" },
				{ Feature::FileGuard, "Protected from launcher purge" },
				{ Feature::Hdr, "HDR: Psycho V" },
				{ Feature::QuickSaves, "Quick Saves ready" },
			};
			for (const auto &row : kRows)
			{
				ImGui::TableNextRow(0, 0.0f);
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(row.label);
				ImGui::TableNextColumn();
				status_badge(row.feature);
			}
			ImGui::EndTable();
		}
	}

	void draw_startup()
	{
		if (!ImGui::CollapsingHeader("Startup", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		option_checkbox("Skip intro videos", options().skip_intro_videos,
			"Skips the videos the game plays while it starts, like the Rockstar Games logo, so you get to the menu "
			"sooner. The menu's own background video still plays.\n\n"
			"Works at game start, so a change applies from the next launch (or right away if the intro is still playing). "
			"Videos later in the game are never touched. The log lists every startup video and whether it was skipped.\n\n"
			"Story mode only.");
		status_detail(Feature::IntroSkip);
		ImGui::Unindent();
		ImGui::Spacing();
	}

	void draw_cutscenes()
	{
		if (!ImGui::CollapsingHeader("Cutscenes", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		option_checkbox("Remove cinematic black bars", options().remove_black_bars,
			"Stops the game drawing the letterbox and pillarbox bars in cutscenes and the cinematic camera, "
			"so they fill your whole screen at native resolution. Takes effect immediately.\n\n"
			"Story mode only. Do not use memory patches in Red Dead Online.");
		status_detail(Feature::BlackBars);
		ImGui::Unindent();
		ImGui::Spacing();
	}

	void draw_graphics_preset()
	{
		int preset = options().graphics_preset.load();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Quality preset");
		ImGui::SameLine();
		bool changed = ImGui::RadioButton("Max (default)", &preset, static_cast<int>(GraphicsPreset::Max));
		ImGui::SameLine();
		changed |= ImGui::RadioButton("Optimized (more FPS)", &preset, static_cast<int>(GraphicsPreset::Optimized));
		help_marker(
			"Max: the RDR2 Max profile as it always was (RDR2MaxSettings.ini).\n\n"
			"Optimized: the community 'recommended settings' list (Digital Foundry style) that keeps almost all of the "
			"look for a lot more FPS, leaning to the higher choice wherever the list says Medium is fine:\n"
			"  Lighting, Reflection, Water, Volumetrics: High\n"
			"  Shadows, Volumetric Lighting, Near Volumetric Res, Grass Shadows: High\n"
			"  Water Physics 3/4, Geometry LOD 3/5, Grass LOD 6/10\n"
			"  Parallax Occlusion, Fur, Water Reflection/Refraction: High\n"
			"  Full-Res AO, Unlocked Raymarch: Off (Tree Tessellation stays on)\n"
			"  Reflection MSAA: 2x\n"
			"Everything else stays as in Max. DLSS/DLAA, no MSAA, no FXAA and no sharpening are kept as the mod sets them.\n\n"
			"Switches quality settings live in Story Mode and saves your choice for the next launch.");
		if (changed)
		{
			options().graphics_preset = preset;
			save_config();
			settings::request_live_preset();
		}
		const auto status = get_status(Feature::LiveQuality);
		if (!status.message.empty())
		{
			status_detail(Feature::LiveQuality);
			if ((status.state == State::Warning || status.state == State::Error) && ImGui::SmallButton("Retry live switch"))
				settings::request_live_preset();
		}
		ImGui::Spacing();
	}

	void draw_settings()
	{
		if (!ImGui::CollapsingHeader("Graphics settings", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();

		if (option_checkbox("Smooth cloth physics (60 Hz)", options().cloth_60hz,
			"Cloth that moves with physics (laundry on lines, flags, tents, sacks, rifle straps and similar) normally "
			"updates only 30 to 40 times a second, so it looks choppy next to everything else. This makes it update "
			"60 times a second.\n\n"
			"It never speeds cloth up: the game moves cloth 1/60 of a second per update, so 60 updates a second is "
			"exactly real time, at any frame rate. Below 60 FPS cloth updates once every frame.\n\n"
			"Switches instantly, no restart. Costs a little more CPU time for cloth."))
			cloth_rate::set_enabled_live(options().cloth_60hz.load());
		status_detail(Feature::Cloth);
		ImGui::Spacing();

		if (option_checkbox("Keep every setting at max", options().keep_max_settings,
			"Writes the max profile (RDR2MaxSettings.ini next to the game) into system.xml and puts it back "
			"whenever the game resets it. The game reads system.xml at launch, so a fix applies from the next start."))
			settings::request_apply();

		ImGui::BeginDisabled(!options().keep_max_settings.load());
		draw_graphics_preset();
		if (option_checkbox("Lock system.xml so the game cannot reset it", options().lock_settings_file,
			"Marks system.xml read-only. This is what stops the resets for good. "
			"While locked, changes made in the game's own menu do not stick; untick 'Keep every setting at max' to change them."))
			settings::request_apply();
		if (option_checkbox("Exclusive fullscreen", options().exclusive_fullscreen,
			"Keeps the game's screen type on Fullscreen (exclusive) instead of Borderless or Windowed. "
			"After Alt+Tab, restores fullscreen if the game lost its previous output mode. "
			"Untick to leave the screen type to the game's menu."))
			settings::request_apply();
		if (option_checkbox("Force TAA off (risky)", options().force_taa_off,
			"Off by default since 1.4.1. Writes TAA = Off while DLSS is on, which the game's menu never allows. "
			"With 1.4.0 this was followed by water glitching and a white screen. Applies from the next launch."))
			settings::request_apply();
		if (option_checkbox("Reflection MSAA 2x (risky)", options().reflection_msaa_2x,
			"Off by default since 1.4.1 (reflection MSAA off). 2x was the other change in 1.4.0 when water started glitching; "
			"reflection MSAA is applied to water reflections. Applies from the next launch."))
			settings::request_apply();
		ImGui::EndDisabled();

		status_detail(Feature::Settings);
		ImGui::Spacing();

		if (ImGui::Button("Apply now", ImVec2(0, 0)))
			settings::request_apply();
		ImGui::SetItemTooltip("Write the profile into system.xml right away.");

		ImGui::SameLine();
		ImGui::BeginDisabled(options().keep_max_settings.load());
		if (ImGui::Button("Capture my in-game settings", ImVec2(0, 0)))
			settings::request_capture();
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Make your own max profile:\n1. Untick 'Keep every setting at max'.\n2. Set everything in the game's menu and apply.\n3. Press this, then tick 'Keep every setting at max' again.");

		ImGui::SameLine();
		ImGui::BeginDisabled(!settings::has_backup());
		if (ImGui::Button("Restore original", ImVec2(0, 0)))
		{
			options().keep_max_settings = false;
			save_config();
			settings::request_restore_backup();
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Put back the system.xml you had before this addon first changed it, and stop enforcing.");

		ImGui::TextDisabled("Profile: %s", settings::profile_path_utf8().c_str());
		ImGui::Unindent();
		ImGui::Spacing();
	}

	void draw_api()
	{
		if (!ImGui::CollapsingHeader("Graphics API", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();

		int preferred = options().preferred_api.load();
		bool changed = false;
		changed |= ImGui::RadioButton("Vulkan", &preferred, static_cast<int>(PreferredApi::Vulkan));
		ImGui::SameLine();
		changed |= ImGui::RadioButton("DirectX 12", &preferred, static_cast<int>(PreferredApi::Dx12));
		ImGui::SameLine();
		changed |= ImGui::RadioButton("Leave as the game has it", &preferred, static_cast<int>(PreferredApi::Unchanged));
		if (changed)
		{
			options().preferred_api = preferred;
			save_config();
			settings::request_apply();
		}

		if (options().psycho_v.load())
			ImGui::TextDisabled("Psycho V (HDR section below) keeps the game on Vulkan; RenoDX has no DirectX 12 version.");

		const settings::Api running = settings::launch_api();
		const settings::Api next = settings::configured_api();
		ImGui::Text("Running now: %s", api_name(running));
		ImGui::SameLine();
		ImGui::TextDisabled("|");
		ImGui::SameLine();
		ImGui::Text("Next launch: %s", api_name(next));
		if (running != settings::Api::Unknown && next != settings::Api::Unknown && running != next)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, kAmber);
			ImGui::TextWrapped("Restart the game to switch. Your max settings carry over. The portable ReShade runtime supports both APIs.");
			ImGui::PopStyleColor();
		}
		const StatusEntry api_status = get_status(Feature::Api);
		if (api_status.state == State::Error)
			status_detail(Feature::Api);
		ImGui::Unindent();
		ImGui::Spacing();
	}

	// ---------------------------------------------------------------- RenoDX values
	// Everything below runs on the render thread (reshade_present and the
	// overlay are both drawn there), so these statics need no lock.

	// A RenoDX nits value saved in its preset (UI or game brightness), as
	// RenoDX uses it.
	float renodx_nits(const char *key)
	{
		float stored = 0.0f;
		const bool found = reshade::get_config_value(nullptr, hdr_mode::kRenoDxPresetSection, key, stored);
		return hdr_mode::ui_nits_in_effect(found, stored);
	}

	// RenoDX's running ShaderInjectData (hdr_mode.hpp, renodx_live.cpp), or
	// nullptr. Searched at most every 5 s until found; dropped (and the
	// fallback logged) if it ever stops looking right.
	float *renodx_data()
	{
		static float *s_data = nullptr;
		static ULONGLONG s_next_search = 0;
		static size_t s_last_matches = static_cast<size_t>(-1); // nothing logged yet
		if (s_data && !hdr_mode::injection_plausible(s_data))
		{
			s_data = nullptr;
			log(LogLevel::Warning, "HDR mode: RenoDX's running settings no longer look right; RenoDX changes apply from the next launch");
		}
		const ULONGLONG now = GetTickCount64();
		if (s_data || now < s_next_search || !GetModuleHandleW(hdr_mode::kRenoDxFile))
			return s_data;
		s_next_search = now + 5000;
		// RenoDX loaded the saved values, so they identify its data.
		int tone_map = hdr_mode::kToneMapPsychoV;
		reshade::get_config_value(nullptr, hdr_mode::kRenoDxPresetSection, hdr_mode::kToneMapKey, tone_map);
		const hdr_mode::InjectionExpect expect {
			static_cast<float>(tone_map), renodx_nits(hdr_mode::kGameNitsKey), renodx_nits(hdr_mode::kUiNitsKey) };
		size_t matches = 0;
		s_data = renodx_live::locate(expect, matches);
		if (matches != s_last_matches)
		{
			s_last_matches = matches;
			if (s_data)
				log(LogLevel::Info, "HDR mode: found RenoDX's running settings; UI brightness and peak brightness apply live");
			else
				log(LogLevel::Warning, "HDR mode: RenoDX's running settings not found (" + std::to_string(matches) +
					" matches); UI and peak brightness apply from the next launch");
		}
		return s_data;
	}

	// Peak brightness matched to the screen the game is on (display_hdr.hpp).
	struct ScreenState
	{
		HMONITOR monitor = nullptr;
		std::optional<bool> windows_hdr;
		display_hdr::Screen screen;
		bool requery = true;
	};
	ScreenState g_screen; // render thread only

	void match_peak_tick()
	{
		static ULONGLONG s_next = 0;
		const ULONGLONG now = GetTickCount64();
		if (now < s_next)
			return;
		s_next = now + 5000;
		if (!options().psycho_v.load() || !options().match_peak_to_screen.load() || !GetModuleHandleW(hdr_mode::kRenoDxFile))
			return;
		const HWND window = fullscreen::game_window();
		if (!window || !IsWindow(window))
			return;
		// Ask DXGI again only when the game moves to another screen or Windows
		// HDR is switched (that changes what the screen reports).
		const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
		const int cached_hdr = g_windows_hdr.load();
		const std::optional<bool> windows_hdr = cached_hdr < 0 ? std::nullopt : std::optional<bool>(cached_hdr == 1);
		if (g_screen.requery || monitor != g_screen.monitor || windows_hdr != g_screen.windows_hdr)
		{
			g_screen.requery = false;
			g_screen.monitor = monitor;
			g_screen.windows_hdr = windows_hdr;
			g_screen.screen = display_hdr::query(monitor);
			const display_hdr::Screen &screen = g_screen.screen;
			char line[256];
			if (screen.found)
				std::snprintf(line, sizeof(line), "HDR mode: screen %s reports peak %.0f nits, full screen %.0f nits, black %.4f nits%s",
					screen.name.c_str(), screen.max_nits, screen.max_full_frame_nits, screen.min_nits, screen.hdr_on ? "" : " (Windows HDR off)");
			else
				std::snprintf(line, sizeof(line), "HDR mode: Windows did not report the brightness of the game's screen");
			log(screen.found ? LogLevel::Info : LogLevel::Warning, line);
		}
		const display_hdr::Screen &screen = g_screen.screen;
		if (!screen.found || !screen.hdr_on)
			return; // SDR reports are no HDR peak; keep RenoDX's value
		const std::optional<float> peak = hdr_mode::peak_for_screen(screen.max_nits);
		if (!peak)
			return;
		float stored = 0.0f;
		const bool has_stored = reshade::get_config_value(nullptr, hdr_mode::kRenoDxPresetSection, hdr_mode::kPeakNitsKey, stored);
		if (!has_stored || hdr_mode::peak_nits_in_effect(true, stored) != *peak)
		{
			reshade::set_config_value(nullptr, hdr_mode::kRenoDxPresetSection, hdr_mode::kPeakNitsKey, *peak);
			log(LogLevel::Info, "HDR mode: RenoDX peak brightness set to " + std::to_string(static_cast<int>(*peak)) + " nits to match " +
				screen.name + (has_stored ? " (was " + std::to_string(static_cast<int>(stored)) + ")" : " (was RenoDX's default)"));
		}
		if (float *data = renodx_data(); data && data[hdr_mode::kInjectionPeakNits] != *peak)
			data[hdr_mode::kInjectionPeakNits] = *peak; // live, from the next frame
	}

	// RenoDX's UI Brightness (hdr_mode.hpp). Live when RenoDX's running data
	// is found: the slider shows and changes that value every frame, as
	// RenoDX's own slider does, and the value is saved to RenoDX's preset key
	// so the next launch starts with it. The saved key is also re-synced from
	// the running value once a second, because RenoDX saves *all* its
	// settings from its own copies when any RenoDX slider moves, which would
	// otherwise put back an older UI brightness. Without the running data
	// (RenoDX changed its layout) the slider only saves the key.
	void draw_ui_brightness()
	{
		static float s_nits = hdr_mode::kUiNitsDefault;
		static bool s_saved_only = false; // changed while not live: applies next launch
		static ULONGLONG s_next_sync = 0;
		const auto save_key = [](float nits) {
			reshade::set_config_value(nullptr, hdr_mode::kRenoDxPresetSection, hdr_mode::kUiNitsKey, nits);
		};
		const ULONGLONG now = GetTickCount64();
		float *const data = renodx_data();
		const bool live = data != nullptr;
		if (now >= s_next_sync)
		{
			s_next_sync = now + 1000;
			if (live)
			{
				s_nits = data[hdr_mode::kInjectionUiNits];
				if (renodx_nits(hdr_mode::kUiNitsKey) != s_nits)
					save_key(s_nits);
			}
			else
				s_nits = renodx_nits(hdr_mode::kUiNitsKey);
		}

		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
		const bool moved = ImGui::SliderFloat("UI brightness", &s_nits, hdr_mode::kUiNitsMin, hdr_mode::kUiNitsMax, "%.0f nits", ImGuiSliderFlags_AlwaysClamp);
		const bool dragging = ImGui::IsItemActive();
		const bool released = ImGui::IsItemDeactivatedAfterEdit();
		ImGui::SameLine();
		const bool reset = ImGui::SmallButton("Default##ui_nits");
		if (reset)
			s_nits = hdr_mode::kUiNitsDefault;
		s_nits = hdr_mode::ui_nits_in_effect(true, std::round(s_nits));
		if (dragging)
			s_next_sync = now + 1000; // keep the dragged value on screen
		if (live && (moved || reset))
			data[hdr_mode::kInjectionUiNits] = s_nits; // next frame, like RenoDX's slider
		if (released || reset)
		{
			save_key(s_nits);
			s_saved_only = !live;
			log(LogLevel::Info, "HDR mode: UI brightness set to " + std::to_string(static_cast<int>(s_nits)) + " nits" +
				(live ? "" : " (applies from the next launch)"));
		}
		help_marker("Brightness of the HUD, menus, map and subtitles in HDR, in nits (RenoDX's UI Brightness; default 203, "
			"the HDR reference white). Lower it if the HUD looks too bright next to the game, raise it if it looks dim. "
			"Changes show right away and are kept for the next launch.\n\n"
			"It is the same setting as UI Brightness in the RenoDX tab: moving that one moves this one too (RenoDX's own "
			"slider only shows a change made here after the next launch).");
		if (!live && s_saved_only)
			ImGui::TextColored(ui::kAmber, "Applies from the next launch (RenoDX's running settings weren't found; see the log)");
	}

	void draw_peak_brightness()
	{
		option_checkbox("Match peak brightness to my screen", options().match_peak_to_screen,
			"Sets RenoDX's Peak Brightness to the peak your screen reports to Windows, so the brightest highlights use "
			"exactly what the screen can show, without clipping or holding back. Uses the Windows HDR Calibration app's "
			"result if you ran it (recommended), otherwise the screen's own data. Applies live and is kept for the next launch.\n\n"
			"Off: Peak Brightness is left to the RenoDX tab.");
		const display_hdr::Screen &screen = g_screen.screen;
		if (!options().match_peak_to_screen.load())
			return;
		if (!screen.found)
			ImGui::TextDisabled("Screen: not read yet");
		else if (!screen.hdr_on)
			ImGui::TextColored(ui::kAmber, "%s: Windows HDR is off, so it reports no HDR peak", screen.name.c_str());
		else
		{
			const std::optional<float> peak = hdr_mode::peak_for_screen(screen.max_nits);
			ImGui::TextDisabled("%s: peak %.0f nits, full screen %.0f nits", screen.name.c_str(), screen.max_nits, screen.max_full_frame_nits);
			if (peak)
				ImGui::TextColored(ui::kGreen, "RenoDX peak brightness: %.0f nits", *peak);
			else
				ImGui::TextColored(ui::kAmber, "The screen's report (%.0f nits) isn't a usable peak; RenoDX's value is kept", screen.max_nits);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Read again##peak"))
			g_screen.requery = true;
		ImGui::SetItemTooltip("Read the screen's brightness again, e.g. after running the Windows HDR Calibration app.");
	}

	void draw_hdr()
	{
		if (!ImGui::CollapsingHeader("HDR", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		int mode = options().psycho_v.load() ? 1 : 0;
		bool changed = ImGui::RadioButton("Psycho V (RenoDX HDR)", &mode, 1);
		ImGui::SameLine();
		changed |= ImGui::RadioButton("Game's own HDR", &mode, 0);
		help_marker("Psycho V is the default tonemapper of the RenoDX HDR mod (renodx-rdr2vk.addon64, beta). RenoDX makes the HDR "
			"from the game's own picture, so the game's HDR setting is held off and the game runs on Vulkan. Windows HDR must be on. "
			"Its sliders (peak brightness etc.) are in the RenoDX tab.\n\n"
			"Game's own HDR turns RenoDX off and the game's HDR on.\n\nEither choice applies from the next launch.");
		if (changed)
		{
			options().psycho_v = mode == 1;
			save_config();
			apply_hdr_mode();
		}
		if (options().psycho_v.load())
		{
			draw_peak_brightness();
			draw_ui_brightness();
		}
		status_detail(Feature::Hdr);
		ImGui::Unindent();
		ImGui::Spacing();
	}

	void draw_dlss()
	{
		if (!ImGui::CollapsingHeader("DLSS and DLAA", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();

		ImGui::TextWrapped("To change versions, close the game and replace nvngx_dlss.dll next to RDR2.exe. "
			"The version below is read from that file at startup.");
		status_detail(Feature::Dlss);

		ImGui::Spacing();
		{
			// DLAA = DLSS at native resolution (best image); DLSS Quality =
			// the game's own Quality mode (renders at about 67%, faster).
			int mode = options().force_dlaa.load() ? 1 : 0;
			bool changed = ImGui::RadioButton("DLAA (native resolution)", &mode, 1);
			ImGui::SameLine();
			changed |= ImGui::RadioButton("DLSS Quality (faster)", &mode, 0);
			help_marker("DLAA renders at your full resolution, DLSS Quality at about two thirds of it, which is faster. "
				"Both use the same DLSS preset, with sharpening and TAA off.\n\n"
				"The switch takes effect the next time the game creates DLSS: at launch, or right away if you change "
				"the resolution or the DLSS setting in the game's menu and change it back.");
			if (changed)
			{
				options().force_dlaa = mode == 1;
				save_config();
				ngx::set_force_dlaa(mode == 1);
				settings::request_apply();
			}
		}
		status_detail(Feature::Dlaa);

		ImGui::Spacing();
		{
			// Index <-> NGX preset value; "Game default" leaves the hint alone.
			static constexpr const char *kPresetItems[] = { "Game default", "A", "B", "C", "D", "E", "F", "J", "K (newest, transformer)" };
			static constexpr uint32_t kPresetValues[] = { 0, 1, 2, 3, 4, 5, 6, 10, 11 };
			int selected = 0;
			for (int i = 0; i < static_cast<int>(std::size(kPresetValues)); ++i)
				if (kPresetValues[i] == options().dlss_preset.load())
					selected = i;
			ImGui::SetNextItemWidth(220.0f);
			if (ImGui::Combo("DLSS preset", &selected, kPresetItems, static_cast<int>(std::size(kPresetItems)), -1))
			{
				options().dlss_preset = kPresetValues[selected];
				ngx::set_forced_preset(kPresetValues[selected]);
				save_config();
			}
			help_marker("Forces this DLSS render preset for every quality mode, DLAA included. K is the newest (transformer model, DLSS 4). "
				"Applies when the game (re)creates DLSS: at launch, or when you change resolution or the DLSS mode.");
			status_detail(Feature::DlssPreset);
		}
		ImGui::Unindent();
	}

	void draw_rockstar_overlay()
	{
		if (!ImGui::CollapsingHeader("Rockstar overlay", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		option_checkbox("Stop Home from opening the Rockstar (Social Club) overlay", options().block_rockstar_overlay,
			"Hides the Home key from Rockstar's Social Club DLLs only, so Home opens ReShade and nothing else. "
			"The game and the launcher's sign-in are not affected. Takes effect immediately.");
		status_detail(Feature::RockstarOverlay);
		ImGui::Unindent();
	}

	void draw_gameplay()
	{
		if (!ImGui::CollapsingHeader("Gameplay", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		option_checkbox("Perfect hunting (every kill is 3 stars)", options().perfect_hunting,
			"Every wild animal becomes a 3-star animal, and every kill counts as a perfect, clean kill, whatever weapon "
			"you use or where you hit it. Skinning or picking it up gives the perfect pelt or carcass and the full, perfect "
			"set of meat, feathers, antlers and other parts.\n\n"
			"Works on animals around you as soon as it's ticked, no restart. Leaves legendary animals, your own horses and "
			"dogs, and animals already skinned alone. Unticking stops it; animals already upgraded stay that way.\n\n"
			"Story mode only. Needs Script Hook RDR2, like Quick Saves.");
		status_detail(Feature::Hunting);
		ImGui::Unindent();
		ImGui::Spacing();
	}

	void draw_cpu_lock()
	{
		if (!ImGui::CollapsingHeader("CPU", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		option_checkbox("Lock the game to the 3D V-Cache CCD", options().pin_x3d_ccd,
			"On a dual-CCD Ryzen X3D (7950X3D, 7900X3D, 9950X3D, 9900X3D), keeps every game thread on the CCD with the "
			"3D V-Cache (the one with the bigger L3 cache), so threads never land on the other CCD. Set when the game "
			"starts and kept for the whole session; other programs still use every core.\n\n"
			"Does nothing on single-CCD chips (7800X3D, 9800X3D) or CPUs without a bigger cache on one CCD. "
			"Turning it off gives the game every core again right away.");
		status_detail(Feature::CpuLock);
		ImGui::Unindent();
		ImGui::Spacing();
	}

	void draw_system_profiles()
	{
		if (!ImGui::CollapsingHeader("G-SYNC, V-Sync and frame cap", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		option_checkbox("Keep the NVIDIA and RTSS profiles set up", options().manage_system_profiles,
			"NVIDIA profile for RDR2: G-SYNC allowed in fullscreen and borderless, V-Sync forced on by the driver "
			"(in-game V-Sync stays off), and Vulkan presented through DXGI (\"Prefer layered on DXGI Swapchain\") so HDR "
			"keeps its colour after Alt+Tab. RTSS profile for RDR2: 120 FPS cap with passive waiting.\n\n"
			"Checked at every launch. When something is wrong, the add-on runs RDR2MaxSetup.exe from the game folder, "
			"which asks Windows for administrator rights once (needed to change these profiles). "
			"Driver changes apply from the next launch; RTSS applies right away.");
		ImGui::SameLine();
		ImGui::BeginDisabled(!options().manage_system_profiles.load() || system_profiles::fix_running());
		if (ImGui::SmallButton(system_profiles::fix_running() ? "Fixing..." : "Fix now"))
			system_profiles::request_fix();
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Run RDR2MaxSetup.exe now (Windows asks for administrator rights).");
		status_detail(Feature::NvidiaProfile);
		status_detail(Feature::RtssLimit);
		ImGui::Unindent();
	}

	void draw_purge_protection()
	{
		if (!ImGui::CollapsingHeader("Purge protection", ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::Indent();
		option_checkbox("Back up the mod files outside the game folder", options().protect_mod_files,
			"The Rockstar launcher can delete files it doesn't know from the game folder. At every launch the add-on copies its files, "
			"ReShade's ini, preset and shaders to %LOCALAPPDATA%\\RDR2Max\\files. "
			"RDR2MaxGuard.exe, set as the Steam launch option, puts back anything missing before the game starts. Takes effect at the next launch.");
		ImGui::TextWrapped("Steam launch option (RDR2 > Properties > General > Launch options):");
		const std::string option = mod_backup::launch_option();
		ImGui::TextDisabled("%s", option.c_str());
		if (ImGui::SmallButton("Copy launch option"))
			ImGui::SetClipboardText(option.c_str());
		status_detail(Feature::FileGuard);
		ImGui::Unindent();
	}

	bool observe_swapchain(reshade::api::device_api api, reshade::api::swapchain_desc &desc, void *hwnd)
    {
        using namespace reshade::api;
        if (api == device_api::vulkan || api == device_api::d3d12)
            fullscreen::observe(static_cast<HWND>(hwnd),
                desc.color_space == color_space::hdr10_pq || desc.color_space == color_space::hdr10_hlg || desc.color_space == color_space::scrgb,
                desc.fullscreen_state);
        return false; // Observe the renderer's own request without changing its format or policy.
    }

	void draw_settings_tab()
	{
		draw_summary();
		ImGui::Spacing();
		draw_startup();
		draw_cutscenes();
		draw_gameplay();
		draw_settings();
		draw_api();
		draw_hdr();
		draw_dlss();
		draw_system_profiles();
		draw_cpu_lock();
		draw_rockstar_overlay();
		draw_purge_protection();
	}

	// Quick Saves is a tab inside the "RDR2 Max" window rather than a second
	// register_overlay window: ReShade docks add-on windows into its tab bar
	// only when it builds a fresh layout, so on an existing install a second
	// window would appear floating (or not where the owner looks). The
	// "RDR2 Max" window is already docked, so its own tab bar always shows.
	//
	// The two tabs can be dragged into either order (1.5.12). The order is
	// saved as QuickSavesTabFirst, and the first tab is the one that is open
	// when the overlay starts: tabs are submitted in the saved order, which
	// ImGui uses as the starting order and selects the first of. After that a
	// reorderable tab bar keeps the dragged order itself; we only read where
	// each tab ended up (its rectangle right after BeginTabItem) and save the
	// order when it changes, which happens only on a drag. The x is read
	// with last_item_left_x(), never ImGui::GetItemRectMin() (1.5.16 crash fix).
	// Left edge (x) of the last ImGui item, for the tab-order check below.
	//
	// ImGui::GetItemRectMin() returns an ImVec2 by value, and that is the one
	// thing this add-on must not call through ReShade's ImGui table (see the
	// ABI note at the top of this file): ReShade's ImGui is built with MSVC,
	// which returns ImVec2 (it has constructors) through a hidden result
	// pointer passed in RCX, while MinGW expects it in RAX and passes no
	// pointer. 1.5.12 to 1.5.15 called it directly, so MSVC's code wrote the
	// result through whatever RCX held (0x2 in the crash dumps) and the game
	// crashed the first time the overlay drew this tab bar, i.e. on every Home
	// press. Here the table entry is called with MSVC's convention instead,
	// exactly like reshade_abi.hpp does for ReShade's own methods. An MSVC or
	// clang-cl build (_MSC_VER) already shares that convention and calls it
	// normally. tests/run_tests.sh fails if any other source file calls an
	// ImVec2/ImVec4-returning ImGui function.
	float last_item_left_x()
	{
#if defined(_MSC_VER)
		return ImGui::GetItemRectMin().x; // abi-checked: MSVC caller, same convention as ReShade
#else
		using MsvcVec2Getter = ImVec2 *(*)(ImVec2 *result);
		ImVec2 result(0.0f, 0.0f);
		// Through void (*)(): the one function-pointer type GCC lets any
		// other be cast to without -Wcast-function-type.
		const auto generic = reinterpret_cast<void (*)()>(imgui_function_table_instance()->GetItemRectMin);
		reinterpret_cast<MsvcVec2Getter>(generic)(&result);
		return result.x;
#endif
	}

	void draw_overlay(reshade::api::effect_runtime *runtime)
	{
		if (!ImGui::BeginTabBar("##rdr2max_tabs", ImGuiTabBarFlags_Reorderable))
			return;
		float settings_x = 0.0f, quick_saves_x = 0.0f;
		const auto settings_tab = [&] {
			const bool open = ImGui::BeginTabItem("Settings", nullptr, 0);
			settings_x = last_item_left_x();
			if (open)
			{
				draw_settings_tab();
				ImGui::EndTabItem();
			}
		};
		const auto quick_saves_tab = [&] {
			const bool open = ImGui::BeginTabItem("Quick Saves", nullptr, 0);
			quick_saves_x = last_item_left_x();
			if (open)
			{
				quick_save_ui::draw(runtime, &save_config);
				ImGui::EndTabItem();
			}
		};
		const bool quick_saves_first = options().quick_saves_tab_first.load();
		if (quick_saves_first)
		{
			quick_saves_tab();
			settings_tab();
		}
		else
		{
			settings_tab();
			quick_saves_tab();
		}
		ImGui::EndTabBar();

		if (settings_x != quick_saves_x && (quick_saves_x < settings_x) != quick_saves_first)
		{
			options().quick_saves_tab_first = quick_saves_x < settings_x;
			save_config();
		}
	}

	// ---------------------------------------------------------------- Quick Saves

	std::atomic<bool> g_overlay_open { false };

	// The save toast is drawn from reshade_overlay, and while any add-on has
	// that event ReShade builds and renders an ImGui frame every frame, even
	// with its overlay closed. So the event is registered only while a toast
	// is on screen (a few seconds per save) and removed again after it, which
	// keeps the add-on off the frame the rest of the time (1.5.8). Registering
	// from reshade_present is safe: it changes a different event's list.
	void update_toast_registration()
	{
		const bool wanted = quick_save::notice_showing();
		if (wanted == g_toast_registered.load())
			return;
		g_toast_registered = wanted;
		if (wanted)
			reshade::register_event<reshade::addon_event::reshade_overlay>(&quick_save_ui::draw_toast);
		else
			reshade::unregister_event<reshade::addon_event::reshade_overlay>(&quick_save_ui::draw_toast);
	}

	void on_present(reshade::api::effect_runtime *runtime)
	{
		quick_save::set_keys_suspended(g_overlay_open.load() || quick_save_ui::assigning_key());
		quick_save::on_present(runtime);
		match_peak_tick();
		update_toast_registration();
	}

	bool on_open_overlay(reshade::api::effect_runtime *, bool open, reshade::api::input_source)
	{
		g_overlay_open = open;
		return false; // never block ReShade's overlay
	}

	void on_destroy_runtime(reshade::api::effect_runtime *)
	{
		quick_save_ui::release_textures();
	}
}

extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon_module, HMODULE reshade_module)
{
	if (!reshade::register_addon(addon_module, reshade_module))
		return false;

	set_log_sink(&log_to_reshade);
	load_config();
	if (read_bool("HideStockEffects", true))
		hide_stock_effects();
	apply_hdr_mode();
	reshade::register_event<reshade::addon_event::create_swapchain>(&observe_swapchain);
	reshade::register_overlay("RDR2 Max", &draw_overlay);
	reshade::register_event<reshade::addon_event::reshade_present>(&on_present);
	reshade::register_event<reshade::addon_event::reshade_open_overlay>(&on_open_overlay);
	reshade::register_event<reshade::addon_event::destroy_effect_runtime>(&on_destroy_runtime);
	std::call_once(g_core_once, &start_core);
	return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon_module, HMODULE reshade_module)
{
	// The core keeps running (the module is pinned); only the ReShade side goes.
	reshade::unregister_event<reshade::addon_event::destroy_effect_runtime>(&on_destroy_runtime);
	reshade::unregister_event<reshade::addon_event::reshade_open_overlay>(&on_open_overlay);
	if (g_toast_registered.exchange(false))
		reshade::unregister_event<reshade::addon_event::reshade_overlay>(&quick_save_ui::draw_toast);
	reshade::unregister_event<reshade::addon_event::reshade_present>(&on_present);
	reshade::unregister_overlay("RDR2 Max", &draw_overlay);
	reshade::unregister_event<reshade::addon_event::create_swapchain>(&observe_swapchain);
	set_log_sink(nullptr);
	reshade::unregister_addon(addon_module, reshade_module);
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
	return TRUE;
}
