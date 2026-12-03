#pragma once
#include <windows.h>

namespace rdr2max::fullscreen
{
    // Inputs from ReShade's create_swapchain event. No driver objects are retained.
    void observe(HWND window, bool hdr_output, bool exclusive_requested);
    void tick();
    // The game's main window (sgaWindow) from its last swapchain, or nullptr.
    HWND game_window();
}
