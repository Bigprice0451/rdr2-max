#include "code_scan.hpp"
#include "win_util.hpp"
#include <windows.h>

namespace rdr2max::code_scan
{
	Module game_module()
	{
		const HMODULE module = GetModuleHandleW(nullptr);
		const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(module);
		const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(reinterpret_cast<const uint8_t *>(module) + dos->e_lfanew);
		return { reinterpret_cast<uintptr_t>(module), nt->OptionalHeader.SizeOfImage };
	}

	bool host_is_rdr2()
	{
		return _wcsicmp(win::file_name(win::module_path(nullptr)).c_str(), L"RDR2.exe") == 0;
	}

	std::vector<std::vector<uintptr_t>> find(const Module &module, const std::vector<pattern::Pattern> &patterns, size_t max_matches)
	{
		std::vector<std::vector<uintptr_t>> hits(patterns.size());
		std::vector<uint8_t> buffer;
		std::vector<size_t> offsets;

		uintptr_t address = module.base;
		const uintptr_t end = module.base + module.size;
		MEMORY_BASIC_INFORMATION info {};
		while (address < end && VirtualQuery(reinterpret_cast<LPCVOID>(address), &info, sizeof(info)) == sizeof(info))
		{
			const uintptr_t region_start = reinterpret_cast<uintptr_t>(info.BaseAddress);
			const uintptr_t region_end = region_start + info.RegionSize;
			const DWORD executable = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
			const bool readable_code = info.State == MEM_COMMIT && (info.Protect & executable) && !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && info.Protect != PAGE_EXECUTE;

			if (readable_code)
			{
				const uintptr_t from = region_start < address ? address : region_start;
				const uintptr_t to = region_end > end ? end : region_end;
				buffer.resize(to - from);
				SIZE_T read = 0;
				if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(from), buffer.data(), buffer.size(), &read) && read == buffer.size())
				{
					for (size_t i = 0; i < patterns.size(); ++i)
					{
						offsets.clear();
						pattern::find_all(buffer.data(), buffer.size(), patterns[i], offsets, max_matches);
						for (const size_t offset : offsets)
							hits[i].push_back(from + offset);
					}
				}
			}
			if (region_end <= address)
				break;
			address = region_end;
		}
		return hits;
	}
}
