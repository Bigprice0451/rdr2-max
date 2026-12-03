// Keeps Settings\system.xml at the max profile and applies the API switch.
//
// RDR2 reads system.xml before ReShade (and so this addon) is loaded, so the
// addon can only make sure the *next* launch starts maxed. It does that by
//  - applying the profile when it starts,
//  - re-applying whenever the game rewrites the file (polled every second),
//  - optionally marking the file read-only, so the game cannot reset it while
//    the addon is not running (that is the reliable fix for the resets; the
//    side effect is that changes made in the game's own menu do not stick).
#pragma once

#include <string>

namespace rdr2max::settings
{
	void start();          // resolve paths, load the profile, first apply
	void tick();           // called by the worker every ~500 ms
	void request_apply();  // re-apply now (options changed)

	// Saves the current system.xml values of every profile setting as the new
	// profile. Only meaningful while "keep max settings" is off, otherwise the
	// file already equals the profile.
	void request_capture();
	void request_live_preset(); // save the selection and apply its quality fields on the game thread
	void request_restore_backup();

	enum class Api { Unknown, Vulkan, Dx12 };
	Api launch_api();      // what the running game was started with
	Api configured_api();  // what system.xml says now (next launch)

	std::string settings_path_utf8();
	std::string profile_path_utf8();
	bool has_backup();
}
