// RDR2MaxGuard.exe: restores the mod files the Rockstar launcher deleted,
// then starts the game. See src/file_guard.hpp for the whole design.
//
// Steam launch option (Properties > General > Launch options):
//   "C:\Users\<you>\AppData\Local\RDR2Max\RDR2MaxGuard.exe" %command%
// Steam replaces %command% with the game's own command line, so the guard
// gets it as its arguments, restores what is missing from
// %LOCALAPPDATA%\RDR2Max\files into the game folder (read from
// game-folder.txt next to it), then runs that command unchanged and waits
// for it, so Steam still sees the game running. Existing files are never
// overwritten. It never blocks the game: a restore problem is logged
// (RDR2MaxGuard.log next to it) and the game starts anyway. Run without
// arguments, it only restores.
#include "file_guard.hpp"
#include "win_util.hpp"
#include <windows.h>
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

	// The raw command line minus our own path, quoting kept exactly as Steam
	// built it (re-quoting parsed arguments could change them).
	std::wstring command_after_self()
	{
		const wchar_t *p = GetCommandLineW();
		if (*p == L'"')
		{
			++p;
			while (*p && *p != L'"')
				++p;
			if (*p == L'"')
				++p;
		}
		else
		{
			while (*p && *p != L' ' && *p != L'\t')
				++p;
		}
		while (*p == L' ' || *p == L'\t')
			++p;
		return p;
	}

	// First token of a command line, unquoted.
	std::wstring first_token(const std::wstring &command)
	{
		if (command.empty())
			return {};
		if (command[0] == L'"')
		{
			const size_t end = command.find(L'"', 1);
			return command.substr(1, end == std::wstring::npos ? std::wstring::npos : end - 1);
		}
		return command.substr(0, command.find_first_of(L" \t"));
	}

	std::wstring trim_line(std::string text)
	{
		while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' '))
			text.pop_back();
		return win::from_utf8(text);
	}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	const std::wstring root = win::parent_directory(win::module_path(nullptr));
	const std::wstring command = command_after_self();
	std::string log = "RDR2MaxGuard " RDR2MAX_VERSION " ran at " + timestamp() + "\r\n";

	// Prefer the physical installation selected by this launch. A Steam
	// library move can leave a valid directory at the old recorded path.
	const std::wstring launcher = first_token(command);
	std::wstring game_folder = win::parent_directory(launcher);
	auto is_game_folder = [](const std::wstring &folder) {
		return !folder.empty() && win::file_exists(folder + L"\\\\RDR2.exe");
	};
	if (!is_game_folder(game_folder))
	{
		game_folder.clear();
		if (const auto marker = win::read_file(root + L"\\\\game-folder.txt", 4096))
			game_folder = trim_line(*marker);
	}

	if (!is_game_folder(game_folder))
		log += "game folder unknown; nothing restored (start the game once with the add-on installed)\r\n";
	else
	{
		const file_guard::Result restore = file_guard::mirror(root + L"\\files", game_folder, true);
		if (restore.copied == 0 && restore.errors.empty())
			log += "all " + std::to_string(restore.unchanged) + " mod files present\r\n";
		for (const std::string &name : restore.copied_names)
			log += "restored " + name + "\r\n";
		for (const std::string &problem : restore.errors)
			log += "could not restore " + problem + "\r\n";
	}

	int exit_code = 0;
	if (command.empty())
		log += "no game command given (not started from Steam); restore only\r\n";
	else
	{
		SetEnvironmentVariableW(file_guard::kGuardEnvironment, L"1");
		std::wstring mutable_command = command; // CreateProcessW may modify the buffer
		STARTUPINFOW startup {};
		startup.cb = sizeof(startup);
		PROCESS_INFORMATION process {};
		if (CreateProcessW(nullptr, mutable_command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
		{
			log += "started the game\r\n";
			std::wstring error;
			win::write_file_atomic(root + L"\\RDR2MaxGuard.log", log, false, error); // written before the wait so the add-on can read it
			CloseHandle(process.hThread);
			WaitForSingleObject(process.hProcess, INFINITE);
			DWORD code = 0;
			GetExitCodeProcess(process.hProcess, &code);
			CloseHandle(process.hProcess);
			return static_cast<int>(code);
		}
		log += "could not start the game: " + win::to_utf8(win::last_error_message(GetLastError())) + "\r\n";
		exit_code = 1;
	}

	std::wstring error;
	win::write_file_atomic(root + L"\\RDR2MaxGuard.log", log, false, error);
	return exit_code;
}
