#include "rockstar_overlay.hpp"
#include "options.hpp"
#include "pe_exports.hpp"
#include "status.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <array>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace rdr2max::rockstar_overlay
{
	namespace
	{
		constexpr UINT kBlockedKey = VK_HOME; // Social Club's overlay key
		// Social Club's DLLs load during the first minute or so; look for them
		// every 2 s for the first 3 minutes, then every 30 s (a module
		// snapshot walks every loaded DLL, 1.5.8).
		constexpr ULONGLONG kScanIntervalMs = 2000;
		constexpr ULONGLONG kLateScanIntervalMs = 30000;
		constexpr ULONGLONG kEarlyScanPeriodMs = 3 * 60 * 1000;
		constexpr wchar_t kSocialClubFolder[] = L"\\social club\\"; // matched case-insensitively in module paths

		// ------------------------------------------------------------ counters

		enum Counter { kKeyState, kRawInput, kWindowMessage, kHookEvent, kCounterCount };
		std::atomic<uint32_t> g_blocked[kCounterCount] = {};

		bool blocking() { return options().block_rockstar_overlay.load(); }

		bool is_key_message(UINT message)
		{
			return message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP;
		}

		bool is_key_down_message(UINT message) { return message == WM_KEYDOWN || message == WM_SYSKEYDOWN; }

		// ------------------------------------------------------------ real functions

		using GetAsyncKeyStateFn = SHORT(WINAPI *)(int);
		using GetKeyStateFn = SHORT(WINAPI *)(int);
		using GetKeyboardStateFn = BOOL(WINAPI *)(PBYTE);
		using GetRawInputDataFn = UINT(WINAPI *)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
		using SetWindowLongPtrFn = LONG_PTR(WINAPI *)(HWND, int, LONG_PTR);
		using SetWindowsHookExAFn = HHOOK(WINAPI *)(int, HOOKPROC, HINSTANCE, DWORD);
		using SetWindowsHookExWFn = HHOOK(WINAPI *)(int, HOOKPROC, HINSTANCE, DWORD);
		using GetProcAddressFn = FARPROC(WINAPI *)(HMODULE, LPCSTR);

		struct RealFunctions
		{
			HMODULE user32 = nullptr;
			GetAsyncKeyStateFn get_async_key_state = nullptr;
			GetKeyStateFn get_key_state = nullptr;
			GetKeyboardStateFn get_keyboard_state = nullptr;
			GetRawInputDataFn get_raw_input_data = nullptr;
			SetWindowLongPtrFn set_window_long_ptr_a = nullptr;
			SetWindowLongPtrFn set_window_long_ptr_w = nullptr;
			SetWindowsHookExAFn set_windows_hook_ex_a = nullptr;
			SetWindowsHookExWFn set_windows_hook_ex_w = nullptr;
			GetProcAddressFn get_proc_address = nullptr;
		};
		RealFunctions g_real; // written once in start(), before anything is patched

		// ------------------------------------------------------------ key state filters

		SHORT WINAPI filter_get_async_key_state(int key)
		{
			const SHORT state = g_real.get_async_key_state(key);
			if (static_cast<UINT>(key) != kBlockedKey || !blocking())
				return state;
			if ((state & 0x8001) != 0)
				g_blocked[kKeyState]++;
			return 0;
		}

		SHORT WINAPI filter_get_key_state(int key)
		{
			const SHORT state = g_real.get_key_state(key);
			if (static_cast<UINT>(key) != kBlockedKey || !blocking())
				return state;
			if ((state & 0x8000) != 0)
				g_blocked[kKeyState]++;
			return 0;
		}

		BOOL WINAPI filter_get_keyboard_state(PBYTE keys)
		{
			const BOOL ok = g_real.get_keyboard_state(keys);
			if (ok && keys != nullptr && blocking())
			{
				if ((keys[kBlockedKey] & 0x80) != 0)
					g_blocked[kKeyState]++;
				keys[kBlockedKey] = 0;
			}
			return ok;
		}

		// Social Club gets its own copy of the raw input packet, so changing it
		// here does not affect what the game reads for the same input.
		UINT WINAPI filter_get_raw_input_data(HRAWINPUT input, UINT command, LPVOID data, PUINT size, UINT header_size)
		{
			const UINT result = g_real.get_raw_input_data(input, command, data, size, header_size);
			if (command != RID_INPUT || data == nullptr || result == static_cast<UINT>(-1) || result < sizeof(RAWINPUTHEADER) + sizeof(RAWKEYBOARD) || !blocking())
				return result;
			RAWINPUT *raw = static_cast<RAWINPUT *>(data);
			if (raw->header.dwType == RIM_TYPEKEYBOARD && raw->data.keyboard.VKey == kBlockedKey)
			{
				if ((raw->data.keyboard.Flags & RI_KEY_BREAK) == 0)
					g_blocked[kRawInput]++;
				raw->data.keyboard.VKey = 0xFF; // "no key"
				raw->data.keyboard.MakeCode = 0;
			}
			return result;
		}

		// ------------------------------------------------------------ window subclassing
		//
		// When Social Club installs its own window procedure, ours goes in its
		// place and calls it for every message except the Home key, which goes
		// straight to the procedure Social Club replaced (the game's), so the
		// game still gets it. One slot per subclass, so chains stay correct.

		constexpr size_t kMaxSubclasses = 8;
		struct SubclassSlot
		{
			std::atomic<bool> used { false };
			WNDPROC social_club = nullptr;
			WNDPROC previous = nullptr;
			bool ansi = false;
		};
		SubclassSlot g_subclasses[kMaxSubclasses];
		std::mutex g_subclass_mutex;
		std::atomic<bool> g_subclass_full_logged { false };

		template <size_t I>
		LRESULT CALLBACK subclass_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
		{
			const SubclassSlot &slot = g_subclasses[I];
			const bool skip_social_club = is_key_message(message) && wparam == kBlockedKey && blocking();
			if (skip_social_club && is_key_down_message(message))
				g_blocked[kWindowMessage]++;
			const WNDPROC target = skip_social_club ? slot.previous : slot.social_club;
			if (target == nullptr)
				return slot.ansi ? DefWindowProcA(window, message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
			return slot.ansi ? CallWindowProcA(target, window, message, wparam, lparam) : CallWindowProcW(target, window, message, wparam, lparam);
		}

		template <size_t... I>
		constexpr auto make_subclass_procs(std::index_sequence<I...>)
		{
			return std::array<WNDPROC, sizeof...(I)> { { &subclass_proc<I>... } };
		}
		constexpr auto kSubclassProcs = make_subclass_procs(std::make_index_sequence<kMaxSubclasses>());

		LONG_PTR set_window_long_ptr(SetWindowLongPtrFn real, bool ansi, HWND window, int index, LONG_PTR value)
		{
			if (index != GWLP_WNDPROC || value == 0)
				return real(window, index, value);

			const std::lock_guard<std::mutex> lock(g_subclass_mutex);

			// Social Club putting back the procedure it replaced: let it through,
			// and give it back its own procedure, as it would get without us.
			for (size_t i = 0; i < kMaxSubclasses; ++i)
			{
				SubclassSlot &slot = g_subclasses[i];
				if (!slot.used.load() || reinterpret_cast<LONG_PTR>(slot.previous) != value)
					continue;
				const LONG_PTR replaced = real(window, index, value);
				if (replaced != reinterpret_cast<LONG_PTR>(kSubclassProcs[i]))
					return replaced; // someone else subclassed on top; leave the chain alone
				slot.used = false;
				return reinterpret_cast<LONG_PTR>(slot.social_club);
			}

			size_t free_slot = kMaxSubclasses;
			for (size_t i = 0; i < kMaxSubclasses; ++i)
				if (!g_subclasses[i].used.load()) { free_slot = i; break; }

			if (free_slot == kMaxSubclasses)
			{
				if (!g_subclass_full_logged.exchange(true))
					log(LogLevel::Warning, "Rockstar overlay: Social Club replaced more window procedures than expected; not filtering the extra one");
				return real(window, index, value);
			}

			SubclassSlot &slot = g_subclasses[free_slot];
			slot.social_club = reinterpret_cast<WNDPROC>(value);
			slot.ansi = ansi;
			slot.previous = nullptr;
			slot.used = true;
			SetLastError(ERROR_SUCCESS); // 0 is a valid result; only GetLastError tells a failure
			const LONG_PTR previous = real(window, index, reinterpret_cast<LONG_PTR>(kSubclassProcs[free_slot]));
			if (previous == 0 && GetLastError() != ERROR_SUCCESS)
			{
				slot.used = false; // the call failed; nothing was installed
				return previous;
			}
			slot.previous = reinterpret_cast<WNDPROC>(previous);
			// Social Club gets back what it would have got without us.
			return previous;
		}

		LONG_PTR WINAPI filter_set_window_long_ptr_a(HWND window, int index, LONG_PTR value)
		{
			return set_window_long_ptr(g_real.set_window_long_ptr_a, true, window, index, value);
		}

		LONG_PTR WINAPI filter_set_window_long_ptr_w(HWND window, int index, LONG_PTR value)
		{
			return set_window_long_ptr(g_real.set_window_long_ptr_w, false, window, index, value);
		}

		// ------------------------------------------------------------ windows hooks

		constexpr size_t kMaxHooks = 8;
		struct HookSlot
		{
			std::atomic<bool> used { false };
			int type = 0;
			HOOKPROC social_club = nullptr;
		};
		HookSlot g_hooks[kMaxHooks];
		std::mutex g_hook_mutex;
		std::atomic<bool> g_hooks_full_logged { false };

		// true = this hook event is the Home key; `down` says whether it is a press.
		bool hook_event_is_blocked_key(int type, WPARAM wparam, LPARAM lparam, bool &down)
		{
			switch (type)
			{
			case WH_KEYBOARD:
				down = (static_cast<uint64_t>(lparam) & 0x80000000ull) == 0;
				return wparam == kBlockedKey;
			case WH_KEYBOARD_LL:
			{
				const auto *event = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lparam);
				down = event != nullptr && (event->flags & LLKHF_UP) == 0;
				return event != nullptr && event->vkCode == kBlockedKey;
			}
			case WH_GETMESSAGE:
			{
				const auto *msg = reinterpret_cast<const MSG *>(lparam);
				down = msg != nullptr && is_key_down_message(msg->message);
				return msg != nullptr && is_key_message(msg->message) && msg->wParam == kBlockedKey;
			}
			case WH_CALLWNDPROC:
			{
				const auto *call = reinterpret_cast<const CWPSTRUCT *>(lparam);
				down = call != nullptr && is_key_down_message(call->message);
				return call != nullptr && is_key_message(call->message) && call->wParam == kBlockedKey;
			}
			case WH_CALLWNDPROCRET:
			{
				const auto *call = reinterpret_cast<const CWPRETSTRUCT *>(lparam);
				down = call != nullptr && is_key_down_message(call->message);
				return call != nullptr && is_key_message(call->message) && call->wParam == kBlockedKey;
			}
			default:
				return false;
			}
		}

		template <size_t I>
		LRESULT CALLBACK hook_proc(int code, WPARAM wparam, LPARAM lparam)
		{
			const HookSlot &slot = g_hooks[I];
			bool down = false;
			if (code >= 0 && blocking() && hook_event_is_blocked_key(slot.type, wparam, lparam, down))
			{
				if (down)
					g_blocked[kHookEvent]++;
				return CallNextHookEx(nullptr, code, wparam, lparam);
			}
			return slot.social_club(code, wparam, lparam);
		}

		template <size_t... I>
		constexpr auto make_hook_procs(std::index_sequence<I...>)
		{
			return std::array<HOOKPROC, sizeof...(I)> { { &hook_proc<I>... } };
		}
		constexpr auto kHookProcs = make_hook_procs(std::make_index_sequence<kMaxHooks>());

		bool is_filtered_hook_type(int type)
		{
			return type == WH_KEYBOARD || type == WH_KEYBOARD_LL || type == WH_GETMESSAGE || type == WH_CALLWNDPROC || type == WH_CALLWNDPROCRET;
		}

		// Our procedure only exists in this process, so only hooks that run here
		// can be wrapped: low-level hooks, and hooks on threads of this process.
		bool hook_runs_in_this_process(int type, DWORD thread_id)
		{
			if (type == WH_KEYBOARD_LL)
				return true;
			if (thread_id == 0)
				return false;
			const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, thread_id);
			if (thread == nullptr)
				return false;
			const bool ours = GetProcessIdOfThread(thread) == GetCurrentProcessId();
			CloseHandle(thread);
			return ours;
		}

		template <typename RealFn>
		HHOOK set_windows_hook(RealFn real, int type, HOOKPROC proc, HINSTANCE module, DWORD thread_id)
		{
			if (proc == nullptr || !is_filtered_hook_type(type) || !hook_runs_in_this_process(type, thread_id))
				return real(type, proc, module, thread_id);

			const std::lock_guard<std::mutex> lock(g_hook_mutex);
			for (size_t i = 0; i < kMaxHooks; ++i)
			{
				if (g_hooks[i].used.load())
					continue;
				g_hooks[i].type = type;
				g_hooks[i].social_club = proc;
				g_hooks[i].used = true;
				const HHOOK hook = real(type, kHookProcs[i], module, thread_id);
				if (hook == nullptr)
					g_hooks[i].used = false;
				// A slot whose hook Social Club later removes stays reserved; there
				// are more slots than Social Club has ever been seen to need.
				return hook;
			}
			if (!g_hooks_full_logged.exchange(true))
				log(LogLevel::Warning, "Rockstar overlay: Social Club installed more hooks than expected; not filtering the extra one");
			return real(type, proc, module, thread_id);
		}

		HHOOK WINAPI filter_set_windows_hook_ex_a(int type, HOOKPROC proc, HINSTANCE module, DWORD thread_id)
		{
			return set_windows_hook(g_real.set_windows_hook_ex_a, type, proc, module, thread_id);
		}

		HHOOK WINAPI filter_set_windows_hook_ex_w(int type, HOOKPROC proc, HINSTANCE module, DWORD thread_id)
		{
			return set_windows_hook(g_real.set_windows_hook_ex_w, type, proc, module, thread_id);
		}

		// ------------------------------------------------------------ import table

		struct FilteredImport
		{
			const char *dll;
			const char *function;
			void *filter;
		};

		// user32 functions Social Club could read the keyboard through.
		const FilteredImport kUser32Imports[] = {
			{ "user32.dll", "GetAsyncKeyState", reinterpret_cast<void *>(&filter_get_async_key_state) },
			{ "user32.dll", "GetKeyState", reinterpret_cast<void *>(&filter_get_key_state) },
			{ "user32.dll", "GetKeyboardState", reinterpret_cast<void *>(&filter_get_keyboard_state) },
			{ "user32.dll", "GetRawInputData", reinterpret_cast<void *>(&filter_get_raw_input_data) },
			{ "user32.dll", "SetWindowLongPtrA", reinterpret_cast<void *>(&filter_set_window_long_ptr_a) },
			{ "user32.dll", "SetWindowLongPtrW", reinterpret_cast<void *>(&filter_set_window_long_ptr_w) },
			{ "user32.dll", "SetWindowsHookExA", reinterpret_cast<void *>(&filter_set_windows_hook_ex_a) },
			{ "user32.dll", "SetWindowsHookExW", reinterpret_cast<void *>(&filter_set_windows_hook_ex_w) },
		};

		FARPROC WINAPI filter_get_proc_address(HMODULE module, LPCSTR name);

		// GetProcAddress, under the names Windows' import libraries use for it.
		const FilteredImport kLoaderImports[] = {
			{ "kernel32.dll", "GetProcAddress", reinterpret_cast<void *>(&filter_get_proc_address) },
			{ "api-ms-win-core-libraryloader-l1-1-0.dll", "GetProcAddress", reinterpret_cast<void *>(&filter_get_proc_address) },
			{ "api-ms-win-core-libraryloader-l1-2-0.dll", "GetProcAddress", reinterpret_cast<void *>(&filter_get_proc_address) },
		};

		// Functions Social Club looks up at run time get the filters too.
		FARPROC WINAPI filter_get_proc_address(HMODULE module, LPCSTR name)
		{
			const FARPROC result = g_real.get_proc_address(module, name);
			if (result == nullptr || module != g_real.user32 || IS_INTRESOURCE(name))
				return result;
			for (const FilteredImport &entry : kUser32Imports)
				if (std::strcmp(name, entry.function) == 0)
					return reinterpret_cast<FARPROC>(entry.filter);
			return result;
		}

		// Points the matching import entries of one module at the filters.
		// Returns how many entries it found (already filtered or newly filtered).
		// Safe to call repeatedly and under the loader lock: only memory and
		// protection calls.
		int filter_module_imports(uint8_t *base)
		{
			int found = 0;
			const auto patch = [&](const FilteredImport &entry)
			{
				uint64_t *slot = pe::find_import(base, entry.dll, entry.function);
				if (slot == nullptr)
					return;
				++found;
				const uint64_t filter = reinterpret_cast<uint64_t>(entry.filter);
				if (*slot == filter)
					return;
				DWORD old_protect = 0;
				if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old_protect))
					return;
				*slot = filter;
				DWORD ignored = 0;
				VirtualProtect(slot, sizeof(*slot), old_protect, &ignored);
			};
			for (const FilteredImport &entry : kUser32Imports)
				patch(entry);
			for (const FilteredImport &entry : kLoaderImports)
				patch(entry);
			return found;
		}

		bool is_social_club_path(const wchar_t *path, size_t length)
		{
			const size_t needle = std::size(kSocialClubFolder) - 1;
			for (size_t i = 0; i + needle <= length; ++i)
				if (_wcsnicmp(path + i, kSocialClubFolder, needle) == 0)
					return true;
			return false;
		}

		// ------------------------------------------------------------ module tracking

		// Bases of Social Club modules already reported in the log (worker only).
		std::vector<uintptr_t> g_logged_modules;
		int g_filtered_imports = 0;     // imports found in the last scan
		int g_social_club_modules = 0;  // Social Club DLLs in the last scan
		bool g_started = false;
		ULONGLONG g_last_scan = 0;
		void *g_notification_cookie = nullptr;

		// ntdll's loader notification types (documented on MSDN, not in the SDK headers).
		struct UnicodeString { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
		struct DllNotificationData { ULONG Flags; const UnicodeString *FullDllName; const UnicodeString *BaseDllName; PVOID DllBase; ULONG SizeOfImage; };
		using NotificationFn = VOID(CALLBACK *)(ULONG reason, const DllNotificationData *data, PVOID context);
		using RegisterFn = LONG(NTAPI *)(ULONG flags, NotificationFn callback, PVOID context, PVOID *cookie);
		constexpr ULONG kReasonLoaded = 1;

		// Filters a Social Club DLL the moment it loads, before its own startup
		// code can install hooks. If the loader writes the import table after
		// this, the next scan (2 s) puts the filters back.
		VOID CALLBACK on_dll_notification(ULONG reason, const DllNotificationData *data, PVOID)
		{
			if (reason != kReasonLoaded || data == nullptr || data->FullDllName == nullptr || data->FullDllName->Buffer == nullptr)
				return;
			if (is_social_club_path(data->FullDllName->Buffer, data->FullDllName->Length / sizeof(wchar_t)))
				filter_module_imports(static_cast<uint8_t *>(data->DllBase));
		}

		// Finds every loaded Social Club DLL and (re)applies the filters. A
		// reference is taken on each module while it is patched so it cannot
		// unload in between.
		void scan_modules()
		{
			const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
			if (snapshot == INVALID_HANDLE_VALUE)
				return; // happens while modules are loading; next scan retries

			int modules = 0;
			int imports = 0;
			MODULEENTRY32W entry {};
			entry.dwSize = sizeof(entry);
			for (BOOL more = Module32FirstW(snapshot, &entry); more; more = Module32NextW(snapshot, &entry))
			{
				if (!is_social_club_path(entry.szExePath, std::wcslen(entry.szExePath)))
					continue;
				HMODULE held = nullptr;
				if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(entry.modBaseAddr), &held) || held == nullptr)
					continue;
				const int found = filter_module_imports(reinterpret_cast<uint8_t *>(held));
				FreeLibrary(held);

				++modules;
				imports += found;
				const uintptr_t base = reinterpret_cast<uintptr_t>(entry.modBaseAddr);
				bool logged = false;
				for (uintptr_t seen : g_logged_modules)
					logged = logged || seen == base;
				if (!logged)
				{
					g_logged_modules.push_back(base);
					log(LogLevel::Info, "Rockstar overlay: " + win::to_utf8(entry.szModule) + " loaded, " + std::to_string(found) + " keyboard-related imports filtered");
				}
			}
			CloseHandle(snapshot);
			g_social_club_modules = modules;
			g_filtered_imports = imports;
		}

		void report()
		{
			if (!blocking())
			{
				set_status(Feature::RockstarOverlay, State::Off, "off (Home opens the Social Club overlay as usual)");
				return;
			}
			if (g_real.user32 == nullptr)
			{
				set_status(Feature::RockstarOverlay, State::Error, "user32.dll functions not found; cannot filter");
				return;
			}
			if (g_social_club_modules == 0)
			{
				set_status(Feature::RockstarOverlay, State::Working, "waiting for Rockstar's Social Club to load");
				return;
			}
			if (g_filtered_imports == 0)
			{
				set_status(Feature::RockstarOverlay, State::Warning, "Social Club is loaded but reads the keyboard some other way; Home cannot be blocked like this");
				return;
			}
			const std::string counts = "Home presses hidden from it so far: key state " + std::to_string(g_blocked[kKeyState].load()) +
				", raw input " + std::to_string(g_blocked[kRawInput].load()) +
				", window messages " + std::to_string(g_blocked[kWindowMessage].load()) +
				", hooks " + std::to_string(g_blocked[kHookEvent].load());
			set_status(Feature::RockstarOverlay, State::Ok, "Home hidden from Social Club (" + std::to_string(g_social_club_modules) + " DLLs, " +
				std::to_string(g_filtered_imports) + " imports filtered). " + counts);
		}
	}

	void start()
	{
		if (g_started)
			return;
		g_started = true;

		g_real.user32 = GetModuleHandleW(L"user32.dll");
		const HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
		g_real.get_async_key_state = win::get_proc<GetAsyncKeyStateFn>(g_real.user32, "GetAsyncKeyState");
		g_real.get_key_state = win::get_proc<GetKeyStateFn>(g_real.user32, "GetKeyState");
		g_real.get_keyboard_state = win::get_proc<GetKeyboardStateFn>(g_real.user32, "GetKeyboardState");
		g_real.get_raw_input_data = win::get_proc<GetRawInputDataFn>(g_real.user32, "GetRawInputData");
		g_real.set_window_long_ptr_a = win::get_proc<SetWindowLongPtrFn>(g_real.user32, "SetWindowLongPtrA");
		g_real.set_window_long_ptr_w = win::get_proc<SetWindowLongPtrFn>(g_real.user32, "SetWindowLongPtrW");
		g_real.set_windows_hook_ex_a = win::get_proc<SetWindowsHookExAFn>(g_real.user32, "SetWindowsHookExA");
		g_real.set_windows_hook_ex_w = win::get_proc<SetWindowsHookExWFn>(g_real.user32, "SetWindowsHookExW");
		g_real.get_proc_address = win::get_proc<GetProcAddressFn>(kernel32, "GetProcAddress");

		// Every filter calls its real function, so all of them must exist
		// before any import is redirected.
		if (!g_real.get_async_key_state || !g_real.get_key_state || !g_real.get_keyboard_state || !g_real.get_raw_input_data ||
			!g_real.set_window_long_ptr_a || !g_real.set_window_long_ptr_w || !g_real.set_windows_hook_ex_a || !g_real.set_windows_hook_ex_w ||
			!g_real.get_proc_address)
		{
			g_real.user32 = nullptr;
			report();
			return;
		}

		const auto register_notification = win::get_proc<RegisterFn>(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
		if (register_notification == nullptr || register_notification(0, &on_dll_notification, nullptr, &g_notification_cookie) != 0)
			log(LogLevel::Warning, "Rockstar overlay: no loader notification; Social Club DLLs are filtered on the next scan instead");

		scan_modules();
		g_last_scan = GetTickCount64();
		report();
	}

	void tick()
	{
		if (!g_started || g_real.user32 == nullptr)
			return;
		const ULONGLONG now = GetTickCount64();
		static const ULONGLONG s_started = now;
		const ULONGLONG interval = now - s_started < kEarlyScanPeriodMs ? kScanIntervalMs : kLateScanIntervalMs;
		if (now - g_last_scan >= interval)
		{
			g_last_scan = now;
			scan_modules();
		}
		report();
	}
}
