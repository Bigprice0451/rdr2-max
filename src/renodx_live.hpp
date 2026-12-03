// Live access to RenoDX's running shader data (1.5.6), for the UI brightness
// slider. See hdr_mode.hpp ("RenoDX's running shader data") for why and how
// the struct is recognised; this file only walks the loaded module.
#pragma once

#include "hdr_mode.hpp"

#include <cstddef>

namespace rdr2max::renodx_live
{
	// Searches the writable sections of the loaded renodx-rdr2vk.addon64 for
	// RenoDX's ShaderInjectData. Returns it when exactly one struct matches,
	// otherwise nullptr; `matches` gets the number of matches (0 also when
	// RenoDX isn't loaded). The pointer stays valid while the game runs:
	// ReShade never unloads RenoDX before the process ends.
	float *locate(const hdr_mode::InjectionExpect &expect, size_t &matches);
}
