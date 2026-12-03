// Connects ngx_params (the DLAA logic) to NVIDIA's driver-side NGX DLL.
//
// The game links NVIDIA's NGX SDK statically; that code loads _nvngx.dll
// from the driver and fetches its exports with GetProcAddress. When the DLL
// loads (seen through LdrRegisterDllNotification, before the SDK looks up any
// export) the export table entries of the functions that hand out parameter
// blocks are pointed at small wrappers, which pass every block they see to
// ngx::hook_parameter_object().
//
// If _nvngx.dll was already loaded when the addon started (unusual), the
// worker instead asks NGX for a parameter block itself, once NGX reports it is
// initialised, which reaches the same vtable.
#pragma once

namespace rdr2max::ngx_hook
{
	void start();
	void tick(); // fallback path only
}
