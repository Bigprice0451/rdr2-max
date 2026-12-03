// User options. Owned by addon_main.cpp (loaded from and saved to the
// [RDR2Max] section of ReShade.ini); the worker reads them through atomics so
// the overlay thread can change them at any time.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>

namespace rdr2max
{
	enum class PreferredApi : int { Unchanged = 0, Vulkan = 1, Dx12 = 2 };

	// Which graphics values "Keep every setting at max" holds (default_profile.hpp), 1.5.18.
	enum class GraphicsPreset : int { Max = 0, Optimized = 1 };

	struct Options
	{
		std::atomic<bool> remove_black_bars { true };
		std::atomic<bool> force_dlaa { true };
		std::atomic<bool> keep_max_settings { true };
		// Max = RDR2MaxSettings.ini as is; Optimized = kOptimizedProfileBody laid
		// over it, plus reflection MSAA 2x. Written to system.xml, so it applies
		// from the next game start.
		std::atomic<int> graphics_preset { static_cast<int>(GraphicsPreset::Max) };
		std::atomic<bool> lock_settings_file { true };
		std::atomic<bool> block_rockstar_overlay { true };
		// G-SYNC + driver V-Sync in the NVIDIA profile and the RTSS 120 FPS
		// cap (system_profiles.hpp).
		std::atomic<bool> manage_system_profiles { true };
		// Back up the mod files outside the game folder (file_guard.hpp).
		std::atomic<bool> protect_mod_files { true };
		// Opt-in since 1.4.1 (default_profile.hpp): TAA off and reflection
		// MSAA 2x were the suspected cause of water glitches / a white screen.
		std::atomic<bool> force_taa_off { false };
		std::atomic<bool> reflection_msaa_2x { false };
		// windowed = 0 in system.xml (owner's request, 1.4.2).
		std::atomic<bool> exclusive_fullscreen { true };
		// NVSDK_NGX_DLSS_Hint_Render_Preset value forced for every DLSS mode;
		// 0 = the game's/driver's choice. Default 11 = preset K.
		std::atomic<uint32_t> dlss_preset { 11 };
		std::atomic<int> preferred_api { static_cast<int>(PreferredApi::Unchanged) };

		// HDR mode (hdr_mode.hpp): true = RenoDX with its Psycho V tonemapper
		// (game HDR off, Vulkan), false = the game's own HDR (RenoDX disabled).
		std::atomic<bool> psycho_v { true };
		// Set RenoDX's peak brightness to the screen's own (display_hdr.hpp), 1.5.7.
		std::atomic<bool> match_peak_to_screen { true };
		// Lock the game to the 3D V-Cache CCD on dual-CCD X3D Ryzens (cpu_affinity.hpp), 1.5.9.
		std::atomic<bool> pin_x3d_ccd { true };
		// Cloth physics at 60 steps a second in real time (cloth_rate.hpp), 1.5.14. Live.
		std::atomic<bool> cloth_60hz { true };
		// Every wild animal 3 stars, every kill perfect (perfect_hunting.hpp), 1.5.15.
		// On by default (the owner asked for it). Live.
		std::atomic<bool> perfect_hunting { true };
		// Skip the startup videos (Rockstar logo etc.) (intro_skip.hpp), 1.5.17.
		// On by default (the owner asked for it). Read at startup.
		std::atomic<bool> skip_intro_videos { true };
		// Which "RDR2 Max" sub-tab is first, and so open when the overlay starts;
		// follows the owner dragging the tabs (1.5.12).
		std::atomic<bool> quick_saves_tab_first { false };

		// Quick Saves (quick_save.hpp). Virtual-key codes, 0 = not assigned;
		// the first defaults to F5 like the Death Stranding mod.
		std::atomic<int> quick_save_keys[3] { 0x74, 0, 0 };
		std::atomic<bool> auto_save { false };
		std::atomic<int> auto_save_minutes { 10 }; // 1-60
		std::atomic<int> keep_quick { 100 };       // 1-100
		std::atomic<int> keep_auto { 15 };         // 1-100

		// Only read at startup; empty means "use the standard location".
		std::wstring settings_xml_override;
	};

	Options &options();
}
