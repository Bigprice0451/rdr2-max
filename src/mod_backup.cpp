#include "mod_backup.hpp"
#include "file_guard.hpp"
#include "status.hpp"
#include "win_util.hpp"
#include <windows.h>

namespace rdr2max::mod_backup
{
	namespace
	{
		constexpr size_t kMaxGuardLogLines = 40;

		std::wstring game_folder() { return win::parent_directory(win::module_path(nullptr)); }

		constexpr ULONGLONG kGuardRecentMs = 15ull * 60 * 1000;

		// The guard sets RDR2MAX_GUARD=1 for what it starts. The Rockstar
		// launcher may start RDR2.exe itself (an already running launcher
		// does not inherit the guard's environment), so a guard log written
		// in the last 15 minutes counts too.
		bool started_by_guard(const std::wstring &root)
		{
			wchar_t value[8] = {};
			if (GetEnvironmentVariableW(file_guard::kGuardEnvironment, value, 8) > 0 && value[0] == L'1')
				return true;
			const win::FileStamp guard_log = win::stamp(root + L"\\RDR2MaxGuard.log");
			if (!guard_log.exists)
				return false;
			FILETIME now_time {};
			GetSystemTimeAsFileTime(&now_time);
			const auto ticks = [](const FILETIME &t) { return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
			const ULONGLONG now = ticks(now_time), written = ticks(guard_log.last_write);
			return written <= now && (now - written) / 10000 < kGuardRecentMs; // FILETIME is in 100 ns units
		}

		// The guard's log of this launch (what it restored), copied into ours.
		void import_guard_log(const std::wstring &root)
		{
			const auto text = win::read_file(root + L"\\RDR2MaxGuard.log", 64 * 1024);
			if (!text)
				return;
			size_t imported = 0;
			for (size_t pos = 0; pos < text->size() && imported < kMaxGuardLogLines;)
			{
				size_t end = text->find('\n', pos);
				if (end == std::string::npos)
					end = text->size();
				std::string line = text->substr(pos, end - pos);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
					line.pop_back();
				if (!line.empty())
				{
					log(LogLevel::Info, "Guard: " + line);
					++imported;
				}
				pos = end + 1;
			}
		}

		// Installs or updates the guard at its fixed path, which the Steam
		// launch option points to. While the game was started through it,
		// that exe is running and can't be replaced; the next launch does it.
		std::string install_guard(const std::wstring &root)
		{
			const std::wstring source = game_folder() + L"\\" + file_guard::kGuardName;
			const std::wstring target = root + L"\\" + file_guard::kGuardName;
			if (!win::file_exists(source))
				return win::file_exists(target) ? std::string() : "RDR2MaxGuard.exe is missing from the game folder";
			if (win::stamp(source) == win::stamp(target))
				return {};
			if (CopyFileW(source.c_str(), target.c_str(), FALSE))
			{
				log(LogLevel::Info, "Purge protection: installed " + win::to_utf8(target));
				return {};
			}
			const DWORD error = GetLastError();
			if (error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED)
				return {}; // running right now; updated next launch
			return "could not copy RDR2MaxGuard.exe: " + win::to_utf8(win::last_error_message(error));
		}
	}

	std::string launch_option()
	{
		return "\"" + win::to_utf8(file_guard::guard_root() + L"\\" + file_guard::kGuardName) + "\" %command%";
	}

	void run_once()
	{
		const std::wstring root = file_guard::guard_root();
		if (root.empty() || (!win::directory_exists(root) && !CreateDirectoryW(root.c_str(), nullptr)))
		{
			set_status(Feature::FileGuard, State::Error, "could not create the backup folder in %LOCALAPPDATA%");
			return;
		}

		// Where the guard restores to.
		std::wstring error;
		const std::string folder_utf8 = win::to_utf8(game_folder());
		const auto stored = win::read_file(root + L"\\game-folder.txt", 4096);
		if (!stored || *stored != folder_utf8)
			win::write_file_atomic(root + L"\\game-folder.txt", folder_utf8, false, error);

		const std::string guard_problem = install_guard(root);
		const bool via_guard = started_by_guard(root);
		if (via_guard)
			import_guard_log(root);

		const file_guard::Result backup = file_guard::mirror(game_folder(), file_guard::backup_root(), false);
		for (const std::string &name : backup.copied_names)
			log(LogLevel::Info, "Purge protection: backed up " + name);
		for (const std::string &problem : backup.errors)
			log(LogLevel::Warning, "Purge protection: could not back up " + problem);

		const std::string summary = std::to_string(backup.copied + backup.unchanged) + " mod files backed up in " + win::to_utf8(file_guard::backup_root());
		if (!guard_problem.empty())
			set_status(Feature::FileGuard, State::Error, summary + "; " + guard_problem);
		else if (!backup.errors.empty())
			set_status(Feature::FileGuard, State::Warning, summary + "; " + std::to_string(backup.errors.size()) + " could not be backed up (see the log)");
		else if (!via_guard)
			set_status(Feature::FileGuard, State::Warning, summary + "; the game was not started through RDR2MaxGuard, so missing files are not restored yet. Set the Steam launch option: " + launch_option());
		else
			set_status(Feature::FileGuard, State::Ok, summary + "; started through RDR2MaxGuard, which restores missing files before every launch");
	}
}
