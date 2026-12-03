// Keeps Rockstar's Social Club in-game overlay from opening on the Home key.
//
// The overlay lives in Rockstar's Social Club DLLs, which are loaded into the
// game from "...\Rockstar Games\Social Club\". Rockstar offers no setting to
// turn it off (the launcher only has one after signing in, and the key cannot
// be removed), and ReShade uses Home for its own overlay.
//
// The add-on points the keyboard-reading user32 imports of those DLLs (and
// only those DLLs) at filters that hide the Home key from them:
//   GetAsyncKeyState, GetKeyState, GetKeyboardState, GetRawInputData,
//   SetWindowLongPtrA/W (window subclassing), SetWindowsHookExA/W (keyboard
//   and message hooks), and GetProcAddress (so looked-up functions are
//   filtered too).
// The game, ReShade and everything else still see Home normally. Nothing in
// Social Club's code is changed, so sign-in and the game's licence check are
// untouched. Each filter counts what it blocked; the status line shows those
// counts, which tells which path Social Club actually uses.
#pragma once

namespace rdr2max::rockstar_overlay
{
	void start(); // before the game loads Social Club, if possible
	void tick();  // patches Social Club DLLs that appeared since; status
}
