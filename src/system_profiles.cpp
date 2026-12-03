#include "system_profiles.hpp"
#include "nvidia_drs.hpp"
#include "options.hpp"
#include "rtss_profile.hpp"
#include "status.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <atomic>
#include <string>
#include <vector>

namespace rdr2max::system_profiles
{
	namespace
	{
		constexpr DWORD kHelperTimeoutMs = 5 * 60 * 1000;
		constexpr wchar_t kHelperName[] = L"RDR2MaxSetup.exe";
		constexpr wchar_t kHelperLogName[] = L"RDR2MaxSetup.log";
		constexpr size_t kMaxHelperLogLines = 40;

		// Worker-thread state.
		bool g_checked_once = false;
		bool g_was_enabled = false;
		bool g_auto_fix_used = false; // once per launch, so a declined prompt is not repeated
		std::string g_last_nvidia_details;
		std::string g_last_rtss_details;

		// Shared with the helper thread / overlay.
		std::atomic<bool> g_fix_requested { false };
		std::atomic<bool> g_fix_running { false };
		std::atomic<bool> g_fix_finished { false };
		std::atomic<bool> g_fix_started { false };  // the process was created
		std::atomic<DWORD> g_fix_code { 0 };        // exit code, or the launch error

		std::wstring game_folder() { return win::parent_directory(win::module_path(nullptr)); }
		std::wstring game_exe_name() { return win::file_name(win::module_path(nullptr)); }

		// Runs the helper elevated and waits for it, off the worker thread
		// (the UAC prompt blocks ShellExecuteEx until it is answered).
		DWORD WINAPI helper_thread(LPVOID)
		{
			const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
			const std::wstring folder = game_folder();
			const std::wstring path = folder + L"\\" + kHelperName;
			const std::wstring parameters = L"\"" + win::module_path(nullptr) + L"\"";

			SHELLEXECUTEINFOW info {};
			info.cbSize = sizeof(info);
			info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
			info.lpVerb = L"runas";
			info.lpFile = path.c_str();
			info.lpParameters = parameters.c_str();
			info.lpDirectory = folder.c_str();
			info.nShow = SW_HIDE;
			if (!ShellExecuteExW(&info))
			{
				g_fix_started = false;
				g_fix_code = GetLastError();
			}
			else
			{
				g_fix_started = true;
				DWORD code = WAIT_TIMEOUT;
				if (info.hProcess != nullptr)
				{
					if (WaitForSingleObject(info.hProcess, kHelperTimeoutMs) == WAIT_OBJECT_0)
						GetExitCodeProcess(info.hProcess, &code);
					CloseHandle(info.hProcess);
				}
				g_fix_code = code;
			}
			if (SUCCEEDED(com))
				CoUninitialize();
			g_fix_finished = true;
			return 0;
		}

		void start_fix(const char *why)
		{
			if (g_fix_running.exchange(true))
				return;
			if (!win::file_exists(game_folder() + L"\\" + kHelperName))
			{
				g_fix_running = false;
				log(LogLevel::Error, std::string("cannot fix the NVIDIA/RTSS profiles: ") + win::to_utf8(kHelperName) + " is missing from the game folder");
				return;
			}
			log(LogLevel::Info, std::string("starting ") + win::to_utf8(kHelperName) + " " + why + " to fix the NVIDIA/RTSS profiles (Windows asks for administrator rights)");
			const HANDLE thread = CreateThread(nullptr, 0, &helper_thread, nullptr, 0, nullptr);
			if (thread == nullptr)
			{
				g_fix_running = false;
				log(LogLevel::Error, "could not start the setup thread");
				return;
			}
			CloseHandle(thread);
		}

		// Copies the helper's log lines into the session log, so the status
		// report shows what it changed.
		void import_helper_log()
		{
			const auto text = win::read_file(game_folder() + L"\\" + kHelperLogName, 64 * 1024);
			if (!text)
				return;
			size_t imported = 0;
			for (size_t pos = 0; pos < text->size() && imported < kMaxHelperLogLines;)
			{
				size_t end = text->find('\n', pos);
				if (end == std::string::npos)
					end = text->size();
				std::string line = text->substr(pos, end - pos);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
					line.pop_back();
				if (!line.empty())
				{
					log(LogLevel::Info, "Setup: " + line);
					++imported;
				}
				pos = end + 1;
			}
		}

		void report_fix_result()
		{
			const DWORD code = g_fix_code.load();
			if (!g_fix_started.load())
			{
				if (code == ERROR_CANCELLED)
					log(LogLevel::Warning, "the administrator prompt was declined, so the NVIDIA/RTSS profiles were not fixed (press 'Fix now' in the overlay to try again)");
				else
					log(LogLevel::Error, "could not start " + win::to_utf8(kHelperName) + ": " + win::to_utf8(win::last_error_message(code)));
				return;
			}
			import_helper_log();
			if (code == WAIT_TIMEOUT)
				log(LogLevel::Warning, win::to_utf8(kHelperName) + " did not finish within 5 minutes");
			else if (code != 0)
				log(LogLevel::Warning, win::to_utf8(kHelperName) + " finished with problems (exit code " + std::to_string(code) + "); see the lines above");
		}

		std::string join(const std::vector<std::string> &lines)
		{
			std::string text;
			for (const std::string &line : lines)
				text += line + "\n";
			return text;
		}

		// Logs each detail line once per change, so drift shows up in the
		// report with old -> new values.
		void log_details(const char *prefix, const std::vector<std::string> &details, std::string &last)
		{
			const std::string joined = join(details);
			if (joined == last)
				return;
			last = joined;
			for (const std::string &line : details)
				log(LogLevel::Info, std::string(prefix) + line);
		}

		const char *fix_hint()
		{
			return g_fix_running.load() ? "; fixing now (approve the Windows prompt)" : "; press 'Fix now' in the overlay";
		}

		void show_nvidia(const nvidia_drs::Report &report)
		{
			log_details("NVIDIA profile: ", report.details, g_last_nvidia_details);
			switch (report.outcome)
			{
			case nvidia_drs::Outcome::Ok:
				set_status(Feature::NvidiaProfile, State::Ok, report.summary);
				break;
			case nvidia_drs::Outcome::NeedsAdmin:
				set_status(Feature::NvidiaProfile, State::Warning, report.summary + fix_hint());
				break;
			case nvidia_drs::Outcome::NoNvapi:
				set_status(Feature::NvidiaProfile, State::Off, report.summary);
				break;
			case nvidia_drs::Outcome::NoProfile:
				set_status(Feature::NvidiaProfile, State::Warning, report.summary);
				break;
			default:
				set_status(Feature::NvidiaProfile, State::Error, report.summary);
			}
		}

		void show_rtss(const rtss::Report &report)
		{
			log_details("RTSS profile: ", report.details, g_last_rtss_details);
			switch (report.outcome)
			{
			case rtss::Outcome::Ok:
				if (rtss::is_running())
					set_status(Feature::RtssLimit, State::Ok, report.summary);
				else
					set_status(Feature::RtssLimit, State::Warning, report.summary + ", but RTSS is not running, so nothing is capped right now");
				break;
			case rtss::Outcome::NeedsFix:
				set_status(Feature::RtssLimit, State::Warning, report.summary + fix_hint());
				break;
			case rtss::Outcome::NotInstalled:
				set_status(Feature::RtssLimit, State::Warning, report.summary);
				break;
			default:
				set_status(Feature::RtssLimit, State::Error, report.summary);
			}
		}
	}

	void tick()
	{
		const bool enabled = options().manage_system_profiles.load();
		if (!enabled)
		{
			if (g_was_enabled || !g_checked_once)
			{
				set_status(Feature::NvidiaProfile, State::Off, "not managed (option off)");
				set_status(Feature::RtssLimit, State::Off, "not managed (option off)");
				g_checked_once = true;
			}
			g_was_enabled = false;
			return;
		}

		bool check_now = !g_was_enabled; // just enabled (or first tick)
		g_was_enabled = true;

		if (g_fix_finished.exchange(false))
		{
			report_fix_result();
			g_fix_running = false;
			check_now = true;
		}
		if (g_fix_requested.exchange(false))
			start_fix("on request");

		// Checked at launch, when the option is switched on and after a fix:
		// driver profile changes only apply at the next launch anyway, so
		// re-reading NVIDIA's whole profile database every minute bought
		// nothing (1.5.8). The "Fix now" button still re-checks.
		if (!check_now && g_checked_once)
			return;
		g_checked_once = true;

		const nvidia_drs::Report nvidia = nvidia_drs::enforce(win::module_path(nullptr).c_str(), false);
		const rtss::Report rtss_report = rtss::enforce(game_exe_name().c_str(), false);
		const bool needs_fix = nvidia.outcome == nvidia_drs::Outcome::NeedsAdmin || rtss_report.outcome == rtss::Outcome::NeedsFix;
		if (needs_fix && !g_auto_fix_used && !g_fix_running.load())
		{
			g_auto_fix_used = true;
			start_fix("automatically");
		}
		show_nvidia(nvidia);
		show_rtss(rtss_report);
	}

	void request_fix() { g_fix_requested = true; }
	bool fix_running() { return g_fix_running.load(); }
}
