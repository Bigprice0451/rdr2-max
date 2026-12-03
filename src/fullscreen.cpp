#include "fullscreen.hpp"
#include "fullscreen_recovery.hpp"
#include "options.hpp"
#include "status.hpp"
#include <cwchar>
#include <mutex>
#include <string>

namespace rdr2max::fullscreen
{
    namespace
    {
        struct Surface
        {
            HWND window = nullptr;
            Mode mode;
        };
        std::mutex surface_mutex;
        Surface surface;

        bool covers_monitor(HWND window)
        {
            RECT rect {};
            MONITORINFO monitor {};
            monitor.cbSize = sizeof(monitor);
            if (!GetWindowRect(window, &rect) ||
                !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
                return false;
            return EqualRect(&rect, &monitor.rcMonitor) != FALSE;
        }

        bool keys_busy()
        {
            for (int key : { VK_MENU, VK_CONTROL, VK_SHIFT, VK_RETURN, VK_LWIN, VK_RWIN })
                if (GetAsyncKeyState(key) & 0x8000)
                    return true;
            return false;
        }

        bool request_fullscreen(HWND window)
        {
            // RDR2 owns both the window mode and the matching HDR render buffers.
            // Use its normal fullscreen shortcut only after its window regains focus.
            INPUT input[4] = {};
            const WORD keys[] = { VK_LMENU, VK_RETURN, VK_RETURN, VK_LMENU };
            for (unsigned i = 0; i < 4; ++i)
            {
                input[i].type = INPUT_KEYBOARD;
                input[i].ki.wVk = keys[i];
                input[i].ki.wScan = static_cast<WORD>(MapVirtualKeyW(keys[i], MAPVK_VK_TO_VSC));
                input[i].ki.dwFlags = i >= 2 ? KEYEVENTF_KEYUP : 0;
            }
            if (GetForegroundWindow() != window || IsIconic(window) || keys_busy())
                return false;
            const UINT sent = SendInput(4, input, sizeof(INPUT));
            if (sent == 1 || sent == 2)
            {
                // Balance key-downs if Windows accepted only a prefix of the batch.
                const UINT first_up = sent == 2 ? 2 : 3;
                SendInput(4 - first_up, &input[first_up], sizeof(INPUT));
            }
            else if (sent == 3)
                SendInput(1, &input[3], sizeof(INPUT));
            return sent == 4;
        }
    }

    void observe(HWND window, bool hdr_output, bool exclusive_requested)
    {
        wchar_t name[32] = {};
        if (!window || !GetClassNameW(window, name, 32) || std::wcscmp(name, L"sgaWindow") != 0)
            return; // Ignore Social Club and other overlay swapchains.
        bool changed;
        {
            const std::lock_guard<std::mutex> lock(surface_mutex);
            changed = surface.window != window || surface.mode.hdr != hdr_output || surface.mode.exclusive != exclusive_requested;
            surface = { window, { hdr_output, exclusive_requested, false } };
        }
        // One line per change of the game's output, so a focus cycle can be
        // read back from the status report (HDR after Alt+Tab, 1.5.4).
        if (changed)
            log(LogLevel::Info, std::string("Fullscreen: RDR2 created its swapchain (") + (hdr_output ? "HDR" : "SDR") + " as requested by the game; RenoDX upgrades it to HDR" +
                (exclusive_requested ? ", exclusive fullscreen requested)" : ", no exclusive fullscreen request)"));
    }

    HWND game_window()
    {
        const std::lock_guard<std::mutex> lock(surface_mutex);
        return surface.window;
    }

    void tick()
    {
        Surface current;
        {
            const std::lock_guard<std::mutex> lock(surface_mutex);
            current = surface;
        }
        // Only the worker thread owns the history below.
        static Recovery recovery;
        static HWND tracked = nullptr;
        const bool enabled = options().exclusive_fullscreen && options().keep_max_settings;
        if (tracked != current.window || !enabled)
        {
            recovery = {};
            tracked = current.window;
        }
        if (!enabled || !tracked || !IsWindow(tracked))
            return;
        const bool focused = GetForegroundWindow() == tracked && !IsIconic(tracked);
        current.mode.fills_monitor = focused && covers_monitor(tracked);
        switch (recovery.sample(focused, current.mode, focused && keys_busy(), GetTickCount64()))
        {
        case Action::Restore:
            if (request_fullscreen(tracked))
                log(LogLevel::Info, "Fullscreen: output changed across focus loss; requested RDR2 fullscreen on return");
            else
            {
                recovery = {};
                log(LogLevel::Warning, "Fullscreen: could not deliver fullscreen shortcut to the focused game");
            }
            break;
        case Action::Confirmed:
            log(LogLevel::Info, "Fullscreen: pre-switch output restored");
            break;
        case Action::Unconfirmed:
            log(LogLevel::Warning, "Fullscreen: pre-switch output was not restored; see Graphics > Screen Type");
            break;
        default:
            break;
        }
    }
}
