// RDR2MaxSetup.exe: writes RDR2's NVIDIA driver profile (G-SYNC, driver
// V-Sync) and RTSS profile (120 FPS cap, passive waiting).
//
// The add-on starts it from the game folder when its read-only check finds
// either profile wrong (system_profiles.cpp); its manifest makes Windows ask
// for administrator rights, which both writes need. It has no window: what it
// did goes to RDR2MaxSetup.log next to it, which the add-on copies into its
// status report. It can also be run by hand (double-click) with the same
// result.
//
// Usage: RDR2MaxSetup.exe ["<full path of the game exe, or its name>"]   (default RDR2.exe)
// Exit code: 0 = both profiles as wanted, 1 = something could not be set.
#include "nvidia_drs.hpp"
#include "rtss_profile.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <shellapi.h>
#include <ctime>
#include <string>

#ifndef RDR2MAX_VERSION
#error "RDR2MAX_VERSION must be defined by the build (CMakeLists.txt)"
#endif

using namespace rdr2max;

namespace
{
	std::string timestamp()
	{
		const std::time_t now = std::time(nullptr);
		std::tm parts {};
		localtime_s(&parts, &now);
		char text[32];
		std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &parts);
		return text;
	}

	// The game's full path (the add-on passes it), or a bare .exe name;
	// default RDR2.exe. Anything else is ignored.
	std::wstring exe_path_argument()
	{
		int count = 0;
		LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &count);
		std::wstring path = L"RDR2.exe";
		if (arguments != nullptr && count >= 2)
		{
			const std::wstring given = arguments[1];
			const bool is_exe = given.size() > 4 && _wcsicmp(given.c_str() + given.size() - 4, L".exe") == 0;
			const bool bare = given.find_first_of(L"\\/:") == std::wstring::npos;
			if (is_exe && (bare || win::file_exists(given)))
				path = given;
		}
		if (arguments != nullptr)
			LocalFree(arguments);
		return path;
	}

	void add_lines(std::string &log, const char *prefix, const std::string &summary, const std::vector<std::string> &details)
	{
		log += std::string(prefix) + summary + "\r\n";
		for (const std::string &line : details)
			log += std::string(prefix) + "  " + line + "\r\n";
	}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	const std::wstring exe_path = exe_path_argument();
	const std::wstring exe = win::file_name(exe_path);
	std::string log = "RDR2MaxSetup " RDR2MAX_VERSION " ran at " + timestamp() + " for " + win::to_utf8(exe_path) + "\r\n";

	const nvidia_drs::Report nvidia = nvidia_drs::enforce(exe_path.c_str(), true);
	add_lines(log, "NVIDIA profile: ", nvidia.summary, nvidia.details);

	const rtss::Report rtss_report = rtss::enforce(exe.c_str(), true);
	add_lines(log, "RTSS profile: ", rtss_report.summary, rtss_report.details);

	const bool nvidia_ok = nvidia.outcome == nvidia_drs::Outcome::Ok || nvidia.outcome == nvidia_drs::Outcome::Fixed;
	const bool rtss_ok = rtss_report.outcome == rtss::Outcome::Ok || rtss_report.outcome == rtss::Outcome::Fixed;

	std::wstring error;
	const std::wstring log_path = win::parent_directory(win::module_path(nullptr)) + L"\\RDR2MaxSetup.log";
	win::write_file_atomic(log_path, log, false, error);
	return nvidia_ok && rtss_ok ? 0 : 1;
}
