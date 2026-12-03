// The HDR brightness range of the screen the game is on (1.5.7, owner's
// request "MAKE SURE THE HDR IS CORRECTLY CALLIBRATED FOR MY SCREEN").
//
// Windows reports it through DXGI (IDXGIOutput6::GetDesc1): MaxLuminance is
// the peak of a small highlight, MaxFullFrameLuminance the whole-screen
// peak, MinLuminance the black level. The values come from the screen's EDID,
// or from the Windows HDR Calibration app's profile when one is applied, so a
// calibration made there is picked up here. Add-on only (dxgi is loaded at
// run time, so the add-on's import table stays as it was).
#pragma once

#include <windows.h>
#include <string>

namespace rdr2max::display_hdr
{
	struct Screen
	{
		bool found = false;          // DXGI knew this monitor
		bool hdr_on = false;         // output is in HDR10 (Windows HDR on)
		std::string name;            // e.g. "AW3423DW" (UTF-8), or the GDI name
		float max_nits = 0.0f;
		float max_full_frame_nits = 0.0f;
		float min_nits = 0.0f;
	};

	// Queries DXGI. Creates a DXGI factory, so call it on a change (monitor,
	// Windows HDR switched), not every frame.
	Screen query(HMONITOR monitor);
}
