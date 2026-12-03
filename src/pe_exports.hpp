// Reads and locates entries of a loaded 64-bit PE image's export and import
// tables.
//
// Exports: used to redirect a handful of _nvngx.dll exports. When that DLL
// loads, the export table entry is changed so the game's GetProcAddress
// returns our wrapper.
// Imports: used to point a few user32 imports of Rockstar's Social Club DLLs
// at filters (rockstar_overlay.cpp).
// Changing a table entry (rather than patching code) needs no disassembler
// and leaves the other party's code untouched.
//
// Platform independent (own struct offsets, bounds checked against the image
// size) so it can be tested on any machine against a real DLL image.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace rdr2max::pe
{
	// SizeOfImage of a mapped PE32+ image, or 0 if the headers are not valid.
	uint32_t image_size(const uint8_t *base);

	struct ExportSlot
	{
		uint32_t *function_rva; // the entry inside AddressOfFunctions
		uint32_t rva;           // its current value
		bool is_forwarder;      // the RVA points at a "dll.func" string, not code
	};

	// Finds the named export of the mapped image at `base`.
	std::optional<ExportSlot> find_export(uint8_t *base, std::string_view name);

	// Finds the import address table entry through which the image at `base`
	// calls `function` from `dll` (DLL name compared case-insensitively,
	// function by name). Imports by ordinal are not matched. Needs the
	// import-name table (OriginalFirstThunk), which every modern linker emits.
	uint64_t *find_import(uint8_t *base, std::string_view dll, std::string_view function);
}
