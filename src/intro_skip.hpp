// "Skip intro videos" option, Windows side (1.5.17).
//
// Skips the videos RDR2 plays while it starts (the Rockstar Games logo and
// any other startup movie before the landing page) by redirecting the game's
// one call to bink2w64.dll!BinkOpenWithOptions during startup.
// intro_skip_rules.hpp explains the game code and the trick.
//
// Lifecycle (worker thread, except the hook, which runs on whichever game
// thread opens a movie):
//   1. At the first tick, if the option is on and the host is RDR2.exe, scan
//      for the call (and keep scanning every tick while the code is still
//      encrypted). Check that the call's import slot really points at
//      bink2w64.dll's BinkOpenWithOptions before touching anything.
//   2. Install: stub page near the game, then swap the 6-byte call atomically.
//   3. While the startup window is open, each movie the game opens is logged;
//      startup videos are cut to one frame when the option is on (read live,
//      so unticking it during the intro plays the rest normally).
//   4. When the landing page's own video opens or 3 minutes have passed, put
//      the game's original call back. After startup nothing of this remains
//      in the game's code.
// The option only matters at startup, so changing it applies from the next
// launch (or right away if the game is still in its intro).
#pragma once

namespace rdr2max::intro_skip
{
	// Call once as early as possible (before the game opens its first movie).
	void start();
	void tick();
}
