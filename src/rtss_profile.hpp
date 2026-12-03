// RDR2's RivaTuner Statistics Server (RTSS) profile: a 120 FPS cap with
// passive waiting.
//
// The owner caps the game with RTSS (below the G-SYNC range's top, the usual
// G-SYNC + driver V-Sync setup). RTSS keeps per-game settings in
// "<RTSS>\Profiles\<exe>.cfg"; see rtss_cfg.hpp for the keys. RTSS lives in
// Program Files, so writing needs administrator rights: the game only checks
// (read-only), and RDR2MaxSetup.exe (tools/setup_main.cpp) writes and then
// tells the running RTSS to reload its profiles (RTSSHooks64.dll's
// UpdateProfiles, the same call other limiter tools use).
#pragma once

#include <string>
#include <vector>

namespace rdr2max::rtss
{
	enum class Outcome
	{
		Ok,           // the profile caps at 120 with passive waiting
		Fixed,        // it did not and has been written
		NeedsFix,     // it does not; writing needs administrator rights
		NotInstalled, // RTSS not found
		Error,
	};

	struct Report
	{
		Outcome outcome = Outcome::Error;
		std::string summary;
		std::vector<std::string> details; // "Limit: 0 -> 120"
	};

	// Checks "<RTSS>\Profiles\<exe_name>.cfg" and, when `write` is true, fixes
	// it (creating it from RTSS's Global profile if missing) and asks RTSS to
	// reload profiles.
	Report enforce(const wchar_t *exe_name, bool write);

	bool is_running(); // RTSS.exe is running (the cap only works while it is)
}
