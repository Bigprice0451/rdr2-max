#include "renodx_live.hpp"

#include <windows.h>

namespace rdr2max::renodx_live
{
	float *locate(const hdr_mode::InjectionExpect &expect, size_t &matches)
	{
		matches = 0;
		const HMODULE module = GetModuleHandleW(hdr_mode::kRenoDxFile);
		if (!module)
			return nullptr;
		const auto *base = reinterpret_cast<const BYTE *>(module);
		const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
		if (dos->e_magic != IMAGE_DOS_SIGNATURE)
			return nullptr;
		const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
		if (nt->Signature != IMAGE_NT_SIGNATURE)
			return nullptr;

		float *result = nullptr;
		const IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
		for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
		{
			// The struct is a mutable global: .data or .bss, never code or
			// read-only data.
			if (!(section->Characteristics & IMAGE_SCN_MEM_WRITE) || section->VirtualAddress % sizeof(float) != 0)
				continue;
			auto *words = reinterpret_cast<float *>(const_cast<BYTE *>(base) + section->VirtualAddress);
			const size_t count = section->Misc.VirtualSize / sizeof(float);
			// Image sections are committed for their whole virtual size; check
			// anyway so a malformed header can never make the scan fault.
			MEMORY_BASIC_INFORMATION info {};
			if (count == 0 || !VirtualQuery(words, &info, sizeof(info)) || info.State != MEM_COMMIT ||
				static_cast<const BYTE *>(info.BaseAddress) + info.RegionSize < reinterpret_cast<const BYTE *>(words + count))
				continue;
			for (const size_t index : hdr_mode::find_injection(words, count, expect))
			{
				++matches;
				result = words + index;
			}
		}
		return matches == 1 ? result : nullptr;
	}
}
