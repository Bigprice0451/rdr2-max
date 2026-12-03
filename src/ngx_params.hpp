// Force DLAA by rewriting the render resolution NGX hands back to the game.
//
// How a DLSS game picks its render resolution: it fills an
// NVSDK_NGX_Parameter block with the output size and the quality mode, runs
// the "optimal settings" callback, then reads "OutWidth"/"OutHeight" back with
// NVSDK_NGX_Parameter::Get(const char*, unsigned int*). Answering those reads
// with the full output size makes the game render at native resolution and
// run DLSS at a 1.0 scale, which is exactly what DLAA is. (Same technique as
// DLSSTweaks' ForceDLAA, MIT licensed, by emoose.)
//
// Why this survives game updates: nothing here touches RDR2.exe. The parameter
// block is an object owned by NVIDIA's driver DLL (_nvngx.dll) and its vtable
// is a stable public ABI (nvsdk_ngx_params.h) that every DLSS game relies on.
//
// Render preset: just before the game creates the DLSS feature, the add-on
// writes the "DLSS.Hint.Render.Preset.<mode>" hints into the same block with
// Set(const char*, unsigned int), for every quality mode including DLAA, so
// whichever mode the game uses runs the chosen preset (default K). Same
// technique as DLSSTweaks' preset override.
//
// The vtable is laid out by MSVC, which places overloaded virtual functions in
// reverse declaration order. tests/msvc_vtable_layout.cpp checks the indices
// below against clang's MSVC ABI implementation.
#pragma once

#include <cstddef>
#include <cstdint>

namespace rdr2max::ngx
{
	inline constexpr size_t kSlotSetUI = 4;  // Set(const char*, unsigned int)
	inline constexpr size_t kSlotGetUI = 12; // Get(const char*, unsigned int*)
	inline constexpr size_t kVtableSlotCount = 17;

	inline constexpr int32_t kResultFailBase = static_cast<int32_t>(0xBAD00000u);
	inline constexpr bool succeeded(int32_t result) { return (static_cast<uint32_t>(result) & 0xFFF00000u) != 0xBAD00000u; }

	// x64 has a single calling convention, so a member function's `this` is just
	// the first argument.
	using GetUIFn = int32_t (*)(void *self, const char *name, unsigned int *out_value);
	using SetUIFn = void (*)(void *self, const char *name, unsigned int value);

	// NVSDK_NGX_DLSS_Hint_Render_Preset values (nvsdk_ngx_defs.h, SDK 310):
	// 0 = default, A..F = 1..6, J = 10, K = 11. G, H and I are reserved.
	inline constexpr uint32_t kPresetDefault = 0;
	inline constexpr uint32_t kPresetK = 11;
	inline constexpr int32_t kFeatureSuperSampling = 1; // NVSDK_NGX_Feature_SuperSampling (DLSS)

	// "K" -> 11. Accepts A-F, J, K (case-insensitive); anything else -> nullopt-like 0xFFFFFFFF.
	inline constexpr uint32_t kPresetInvalid = 0xFFFFFFFFu;
	uint32_t preset_from_letter(const char *text);
	char preset_letter(uint32_t preset); // 11 -> 'K', 0 -> '-'

	// 0 = leave the game's choice alone.
	void set_forced_preset(uint32_t preset);
	uint32_t forced_preset();

	// Writes the preset hint for every DLSS quality mode into `param_object`
	// and reads them back. Returns how many hints read back as `preset`
	// (6 when all worked). Does nothing and returns 0 for preset 0.
	int apply_preset(void *param_object, uint32_t preset);

	// Writes `value` to `*slot`, which lives in read-only memory. Supplied by the
	// platform layer (VirtualProtect on Windows, a plain store in tests).
	using WritePointerFn = bool (*)(void **slot, void *value);

	void set_force_dlaa(bool enabled);
	bool force_dlaa();

	enum class HookResult { Installed, AlreadyInstalled, Invalid, TooManyVtables, WriteFailed };

	// Hooks GetUI in the vtable of `param_object` (an NVSDK_NGX_Parameter*).
	// Safe to call for every parameter block the game receives: each vtable is
	// patched once.
	HookResult hook_parameter_object(void *param_object, WritePointerFn write_pointer);

	struct Stats
	{
		uint32_t hooked_vtables;
		uint32_t overrides;        // how many reads were answered with native size
		uint32_t last_render_width;  // what the game asked DLSS to render at (before override)
		uint32_t last_render_height;
		uint32_t last_output_width;
		uint32_t last_output_height;
		uint32_t preset_applications; // DLSS creations the preset was written for
		uint32_t last_preset_verified; // hints read back correctly on the last one (of 6)
	};
	Stats stats();

	// The replacement GetUI. Exposed for tests.
	int32_t hooked_get_ui(void *self, const char *name, unsigned int *out_value);
}
