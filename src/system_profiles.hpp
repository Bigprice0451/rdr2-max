// Keeps the settings that live outside the game in place: RDR2's NVIDIA
// driver profile (G-SYNC + driver V-Sync, nvidia_drs.hpp) and its RTSS
// profile (120 FPS cap, passive waiting, rtss_profile.hpp).
//
// Both are checked read-only at launch (and after a fix). When one is wrong
// (never set up yet, or something changed it, e.g. a driver reinstall or the
// NVIDIA app), the add-on starts RDR2MaxSetup.exe from the game folder. Its
// manifest asks Windows for administrator rights (one UAC prompt), it writes
// both profiles and its log (RDR2MaxSetup.log), and the add-on re-checks and
// copies that log into its own. This happens automatically at most once per
// launch, so a declined prompt is not repeated; the overlay's "Fix now"
// button runs it again on request.
#pragma once

namespace rdr2max::system_profiles
{
	void tick();         // worker thread
	void request_fix();  // overlay button: run the helper now
	bool fix_running();
}
