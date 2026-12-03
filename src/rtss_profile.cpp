#include "rtss_profile.hpp"
#include "rtss_cfg.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <optional>

namespace rdr2max::rtss
{
	namespace
	{
		constexpr size_t kMaxProfileBytes = 1 << 20;

		std::optional<std::wstring> registry_install_path(const wchar_t *key)
		{
			wchar_t buffer[MAX_PATH * 2] = {};
			DWORD size = sizeof(buffer);
			if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"InstallPath", RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS)
				return std::nullopt;
			std::wstring path = buffer;
			// Some versions store the path of RTSS.exe instead of the folder.
			if (path.size() > 4 && _wcsicmp(path.c_str() + path.size() - 4, L".exe") == 0)
				path = win::parent_directory(path);
			return path;
		}

		// The installer writes HKLM\SOFTWARE\Unwinder\RTSS (32-bit view).
		std::optional<std::wstring> install_directory()
		{
			for (const wchar_t *key : { L"SOFTWARE\\WOW6432Node\\Unwinder\\RTSS", L"SOFTWARE\\Unwinder\\RTSS" })
				if (const auto path = registry_install_path(key); path && win::directory_exists(*path + L"\\Profiles"))
					return path;
			const std::wstring fallback = L"C:\\Program Files (x86)\\RivaTuner Statistics Server";
			if (win::directory_exists(fallback + L"\\Profiles"))
				return fallback;
			return std::nullopt;
		}

		// Tells the running RTSS to re-read its profile files.
		bool reload_profiles(const std::wstring &directory)
		{
			const HMODULE hooks = LoadLibraryExW((directory + L"\\RTSSHooks64.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
			if (hooks == nullptr)
				return false;
			using UpdateProfilesFn = void(WINAPI *)();
			const auto update = win::get_proc<UpdateProfilesFn>(hooks, "UpdateProfiles");
			if (update != nullptr)
				update();
			FreeLibrary(hooks);
			return update != nullptr;
		}
	}

	bool is_running()
	{
		const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (snapshot == INVALID_HANDLE_VALUE)
			return false;
		PROCESSENTRY32W entry {};
		entry.dwSize = sizeof(entry);
		bool found = false;
		for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry))
			found = _wcsicmp(entry.szExeFile, L"RTSS.exe") == 0;
		CloseHandle(snapshot);
		return found;
	}

	Report enforce(const wchar_t *exe_name, bool write)
	{
		Report report;
		const auto directory = install_directory();
		if (!directory)
		{
			report.outcome = Outcome::NotInstalled;
			report.summary = "RivaTuner Statistics Server is not installed";
			return report;
		}

		const std::wstring profiles = *directory + L"\\Profiles";
		const std::wstring global_path = profiles + L"\\Global";
		const std::wstring app_path = profiles + L"\\" + exe_name + L".cfg";
		const auto global = win::read_file(global_path, kMaxProfileBytes);
		if (!global)
		{
			report.outcome = Outcome::Error;
			report.summary = "could not read RTSS's Global profile (" + win::to_utf8(global_path) + ")";
			return report;
		}

		const auto existing = win::read_file(app_path, kMaxProfileBytes);
		// A new game profile starts as a copy of Global, as RTSS itself does.
		std::string text = existing ? *existing : *global;
		if (!existing)
			report.details.push_back("no RTSS profile for " + win::to_utf8(exe_name) + " yet");

		int wrong = 0;
		for (const WantedValue &wanted : kWanted)
		{
			if (wanted.needs_key_in_global && !get_value(*global, wanted.key))
			{
				report.details.push_back(std::string("this RTSS version has no ") + wanted.key + " setting; " + wanted.label + " not set");
				continue;
			}
			const auto current = get_value(text, wanted.key);
			if (existing && current && *current == wanted.value)
				continue;
			++wrong;
			report.details.push_back(std::string(wanted.key) + ": " + (current ? *current : std::string("missing")) + " -> " + wanted.value);
			if (write)
				set_value(text, kLimiterSection, wanted.key, wanted.value);
		}

		if (wrong == 0)
		{
			report.outcome = Outcome::Ok;
			report.summary = "RTSS caps RDR2 at " + std::to_string(kFpsCap) + " FPS with passive waiting";
			return report;
		}
		if (!write)
		{
			report.outcome = Outcome::NeedsFix;
			report.summary = std::to_string(wrong) + " RTSS profile setting(s) not as wanted (" + std::to_string(kFpsCap) + " FPS cap, passive waiting)";
			return report;
		}

		std::wstring error;
		if (!win::write_file_atomic(app_path, text, false, error))
		{
			report.outcome = Outcome::Error;
			report.summary = "could not write " + win::to_utf8(app_path) + " (" + win::to_utf8(error) + ")";
			return report;
		}
		const bool reloaded = reload_profiles(*directory);
		report.outcome = Outcome::Fixed;
		report.summary = "set RTSS to cap RDR2 at " + std::to_string(kFpsCap) + " FPS with passive waiting" +
			(reloaded ? std::string("; RTSS reloaded its profiles") : std::string("; restart RTSS to load it"));
		return report;
	}
}
