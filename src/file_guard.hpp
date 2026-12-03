// Protection against the Rockstar launcher deleting the mod files.
//
// The owner reports that the Rockstar launcher periodically removes files it
// does not know from the game folder. Everything this project puts there
// (the add-on, its helper and guard, ReShade's ini/preset/shaders, a DX12 ReShade dxgi.dll) is therefore mirrored to a backup folder
// outside the game folder, %LOCALAPPDATA%\RDR2Max\files, and restored from
// there before the game starts:
//
//  - The add-on (in the game) refreshes the backup at every launch: a file
//    is copied when it is missing from the backup or its size/time differ.
//    It also copies RDR2MaxGuard.exe to %LOCALAPPDATA%\RDR2Max and writes
//    the game folder's path to %LOCALAPPDATA%\RDR2Max\game-folder.txt.
//  - RDR2MaxGuard.exe (tools/guard_main.cpp) is the Steam launch option
//    `"%LOCALAPPDATA%\RDR2Max\RDR2MaxGuard.exe" %command%`. It copies back
//    every backed-up file that is missing from the game folder, then starts
//    the game (Steam's %command%) and waits for it. Existing files are never
//    overwritten, so the guard can't undo a change made since the last backup.
//  - The guard sets RDR2MAX_GUARD=1 for the game, so the add-on can show
//    whether the launch option is in place.
#pragma once

#include <string>
#include <vector>

namespace rdr2max::file_guard
{
	// Relative to the game folder. Folders are protected recursively.
	inline constexpr const wchar_t *kProtectedFiles[] = {
		L"RDR2Max.addon64", L"RDR2MaxSetup.exe", L"RDR2MaxGuard.exe", L"RDR2MaxSettings.ini",
		L"ReShade.ini", L"ReShadePreset.ini", L"dxgi.dll",
		L"RDR2MaxPortable.asi", L"RDR2Max-vulkan\\ReShade.json",
		L"renodx-rdr2vk.addon64", // HDR mode (hdr_mode.hpp)
		L"ScriptHookRDR2.dll", L"dinput8.dll", L"RDR2MaxScriptHook.asi", // Quick Saves (script_hook.hpp)
	};
	inline constexpr const wchar_t *kProtectedFolders[] = { L"reshade-shaders" };

	inline constexpr wchar_t kGuardName[] = L"RDR2MaxGuard.exe";
	inline constexpr wchar_t kGuardEnvironment[] = L"RDR2MAX_GUARD";

	struct Result
	{
		int copied = 0;
		int unchanged = 0;
		std::vector<std::string> copied_names; // relative paths
		std::vector<std::string> errors;
	};

	// %LOCALAPPDATA%\RDR2Max (empty if it can't be found).
	std::wstring guard_root();
	std::wstring backup_root(); // guard_root() + \files

	// Copies the protected files from `from` to `to`. When `only_missing` is
	// true, files that already exist in `to` are left alone (restore);
	// otherwise a file is copied when it is missing or its size or write
	// time differ (backup). Folders are created as needed.
	Result mirror(const std::wstring &from, const std::wstring &to, bool only_missing);
}
