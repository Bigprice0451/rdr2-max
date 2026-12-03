// Whether Windows HDR is on (RenoDX's Psycho V needs it). Add-on only: uses
// user32's display configuration API, which the guard and setup helper
// don't link.
#pragma once

#include <optional>

namespace rdr2max::windows_hdr
{
	// "Use HDR" in Windows display settings: true if it is on for any active
	// display, false if on none, nullopt if Windows couldn't say.
	std::optional<bool> enabled();
}
