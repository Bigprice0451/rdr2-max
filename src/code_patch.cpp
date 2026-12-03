#include "code_patch.hpp"
#include "cloth_patch.hpp" // atomic_window
#include <windows.h>
#include <cstring>

namespace rdr2max::code_patch
{
	namespace
	{
		// lock cmpxchg16b on a 16-byte aligned address (every x64 CPU that runs
		// Windows 10/11 has it). MinGW has no
		// InterlockedCompareExchange128, so it is written out there.
		bool compare_exchange_16(uintptr_t address, const uint64_t (&expected)[2], const uint64_t (&wanted)[2])
		{
#ifdef _MSC_VER
			LONG64 comparand[2] = { static_cast<LONG64>(expected[0]), static_cast<LONG64>(expected[1]) };
			return InterlockedCompareExchange128(reinterpret_cast<volatile LONG64 *>(address), static_cast<LONG64>(wanted[1]), static_cast<LONG64>(wanted[0]), comparand) != 0;
#else
			uint64_t low = expected[0], high = expected[1];
			bool equal = false;
			asm volatile("lock cmpxchg16b %[target]"
				: [target] "+m"(*reinterpret_cast<volatile __int128 *>(address)), "+a"(low), "+d"(high), "=@ccz"(equal)
				: "b"(wanted[0]), "c"(wanted[1])
				: "memory");
			return equal;
#endif
		}
	}

	// Reserves a page whose address is within rel32 reach of `target`
	// (both directions), walking free regions with VirtualQuery.
	uint8_t *allocate_near(uintptr_t target)
	{
		SYSTEM_INFO info {};
		GetSystemInfo(&info);
		const uintptr_t granularity = info.dwAllocationGranularity;
		const uintptr_t reach = 0x7FF00000; // a little under 2 GB, room for the cave itself
		const uintptr_t low = target > reach ? target - reach : granularity;
		const uintptr_t high = target + reach;

		uintptr_t address = (low + granularity - 1) & ~(granularity - 1);
		MEMORY_BASIC_INFORMATION region {};
		while (address < high && VirtualQuery(reinterpret_cast<LPCVOID>(address), &region, sizeof(region)) == sizeof(region))
		{
			const uintptr_t start = reinterpret_cast<uintptr_t>(region.BaseAddress);
			const uintptr_t end = start + region.RegionSize;
			if (region.State == MEM_FREE)
			{
				const uintptr_t candidate = (start + granularity - 1) & ~(granularity - 1);
				if (candidate + info.dwPageSize <= end && candidate + info.dwPageSize <= high)
				{
					// RWX: the cave's on/off byte sits next to its code and is
					// written while the game runs. One page, never freed (the
					// game jumps into it until the process exits).
					if (void *page = VirtualAlloc(reinterpret_cast<LPVOID>(candidate), info.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE))
						return static_cast<uint8_t *>(page);
				}
			}
			if (end <= address)
				break;
			address = end;
		}
		return nullptr;
	}

	// Replaces `expected` with `wanted` (both `length` bytes) at `site`
	// with one locked compare-exchange of the aligned block around it.
	bool swap_atomically(uintptr_t site, const uint8_t *expected, const uint8_t *wanted, size_t length)
	{
		const auto window = cloth_patch::atomic_window(site, length);
		if (!window)
			return false;
		const size_t at = static_cast<size_t>(site - window->start);

		DWORD old_protect = 0;
		if (!VirtualProtect(reinterpret_cast<LPVOID>(window->start), window->size, PAGE_EXECUTE_READWRITE, &old_protect))
			return false;

		bool done = false;
		alignas(16) uint8_t before[16];
		alignas(16) uint8_t after[16];
		std::memcpy(before, reinterpret_cast<const void *>(window->start), window->size);
		if (std::memcmp(before + at, expected, length) == 0)
		{
			std::memcpy(after, before, window->size);
			std::memcpy(after + at, wanted, length);
			if (window->size == 8)
			{
				LONG64 old_value, new_value;
				std::memcpy(&old_value, before, 8);
				std::memcpy(&new_value, after, 8);
				done = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64 *>(window->start), new_value, old_value) == old_value;
			}
			else
			{
				uint64_t comparand[2], exchange[2];
				std::memcpy(comparand, before, 16);
				std::memcpy(exchange, after, 16);
				done = compare_exchange_16(window->start, comparand, exchange);
			}
		}

		DWORD ignored = 0;
		VirtualProtect(reinterpret_cast<LPVOID>(window->start), window->size, old_protect, &ignored);
		FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(window->start), window->size);
		return done;
	}
}
