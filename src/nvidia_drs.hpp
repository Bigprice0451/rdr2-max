// RDR2's NVIDIA driver profile: G-SYNC and V-Sync forced at driver level, and
// the Vulkan present method set so HDR survives Alt+Tab.
//
// The owner wants G-SYNC working with V-Sync done by the driver (in-game
// V-Sync off), which is NVIDIA's recommended G-SYNC setup. Those live in the
// driver's application profile for RDR2.exe (the same settings NVIDIA Profile
// Inspector shows), read and written through NVAPI's DRS functions.
//
// Reading works from any process. Saving the profile database needs
// administrator rights, so the game itself only checks (write = false); the
// addon then starts RDR2MaxSetup.exe (tools/setup_main.cpp), which Windows
// runs as administrator after a UAC prompt, and that writes it (write = true).
// The addon re-checks at every launch (system_profiles.cpp).
//
// NVAPI is loaded at run time from nvapi64.dll (part of the NVIDIA driver);
// the struct layouts, status codes and IDs are copied from NVIDIA's public
// NVAPI SDK (github.com/NVIDIA/nvapi: nvapi.h, nvapi_lite_common.h,
// nvapi_interface.h, NvApiDriverSettings.h; checked 2026-12-01).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rdr2max::nvidia_drs
{
	struct WantedSetting
	{
		uint32_t id;
		uint32_t value;
		const char *name;       // as NVIDIA Profile Inspector names it
		const char *value_name;
	};

	// NvApiDriverSettings.h
	inline constexpr WantedSetting kWanted[] = {
		{ 0x00A879CF, 0x47814940, "Vertical Sync", "Force on" },                     // VSYNCMODE_ID = VSYNCMODE_FORCEON
		{ 0x10A879CF, 0x00000000, "G-SYNC", "Allow" },                               // VRR_APP_OVERRIDE_ID = VRR_APP_OVERRIDE_ALLOW
		{ 0x1194F158, 0x00000002, "G-SYNC mode", "Fullscreen and windowed" },        // VRR_MODE_ID = VRR_MODE_FULLSCREEN_AND_WINDOWED (the game runs borderless)
		// OGL_CPL_PREFER_DXPRESENT_ID = OGL_CPL_PREFER_DXPRESENT_PREFER_ENABLED (1.5.4).
		// With the default ("Auto") the driver presents RDR2's Vulkan HDR
		// swapchain itself in fullscreen; after Alt+Tab the picture comes back
		// washed out / desaturated, although the game never recreates the
		// swapchain (ReShade.log keeps hdr10_st2084). Layered on DXGI hands the
		// frames to a DXGI flip-model swapchain, which Windows keeps in HDR across
		// focus changes and promotes to independent flip in fullscreen.
		{ 0x20D690F8, 0x00000001, "Vulkan/OpenGL present method", "Prefer layered on DXGI Swapchain" },
	};

	enum class Outcome
	{
		Ok,          // every setting already as wanted
		Fixed,       // some were wrong and have been written (applies from the next launch)
		NeedsAdmin,  // some are wrong; writing them needs administrator rights
		NoNvapi,     // no NVIDIA driver / NVAPI
		NoProfile,   // the driver has no profile for the executable
		Error,
	};

	struct Report
	{
		Outcome outcome = Outcome::Error;
		std::string summary;               // one line for the overlay / status file
		std::vector<std::string> details;  // one line per setting ("Vertical Sync: Use the 3D application setting -> Force on")
	};

	// Checks the driver profile that applies to `exe_path` (full path of
	// RDR2.exe, or just the file name) and, when `write` is true, sets every
	// wanted value that differs and saves the database.
	Report enforce(const wchar_t *exe_path, bool write);
}
