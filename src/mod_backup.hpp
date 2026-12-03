// Add-on side of the purge protection (see file_guard.hpp): keeps the backup
// in %LOCALAPPDATA%\RDR2Max up to date and reports whether the game was
// started through RDR2MaxGuard.exe (the Steam launch option).
#pragma once

#include <string>

namespace rdr2max::mod_backup
{
	void run_once();            // worker thread, first tick
	std::string launch_option(); // the Steam launch option text (UTF-8)
}
