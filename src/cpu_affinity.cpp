#include "cpu_affinity.hpp"
#include "ccd_pick.hpp"
#include "options.hpp"
#include "status.hpp"

#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

namespace rdr2max::cpu_affinity
{
	namespace
	{
		// Used by the start-up thread, then only by the worker.
		bool g_topology_read = false;
		std::optional<ccd_pick::Choice> g_choice;
		ccd_pick::NoLock g_why = ccd_pick::NoLock::None;
		bool g_applied = false; // the game is locked by us

		std::vector<ccd_pick::L3> read_l3_caches()
		{
			std::vector<ccd_pick::L3> caches;
			DWORD size = 0;
			GetLogicalProcessorInformationEx(RelationCache, nullptr, &size);
			if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0)
				return caches;
			std::vector<BYTE> buffer(size);
			auto *first = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(buffer.data());
			if (!GetLogicalProcessorInformationEx(RelationCache, first, &size))
				return caches;
			for (DWORD offset = 0; offset < size;)
			{
				const auto *info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(buffer.data() + offset);
				if (info->Size == 0)
					break;
				if (info->Relationship == RelationCache && info->Cache.Level == 3)
					caches.push_back({ info->Cache.CacheSize, info->Cache.GroupMask.Group, static_cast<uint64_t>(info->Cache.GroupMask.Mask) });
				offset += info->Size;
			}
			return caches;
		}

		std::string describe(const ccd_pick::Choice &choice)
		{
			char text[160];
			std::snprintf(text, sizeof(text), "locked to the 3D V-Cache CCD (%d logical processors, %llu MB L3, mask 0x%llX)",
				ccd_pick::count_bits(choice.mask), static_cast<unsigned long long>(choice.size_bytes >> 20),
				static_cast<unsigned long long>(choice.mask));
			return text;
		}
	}

	// Start-up thread first, then only the worker: never two at once.
	void evaluate()
	{
		if (!options().pin_x3d_ccd.load())
		{
			if (g_applied)
			{
				// Turned off in the overlay: give the game every core again.
				DWORD_PTR process = 0, system = 0;
				if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system) && SetProcessAffinityMask(GetCurrentProcess(), system))
					g_applied = false;
			}
			set_status(Feature::CpuLock, State::Off, g_applied ? "off, but the game's cores could not be restored until restart" : "off (PinToX3DCcd=0)");
			return;
		}
		if (!g_topology_read)
		{
			g_topology_read = true;
			g_choice = ccd_pick::pick(read_l3_caches(), &g_why);
		}
		if (!g_choice)
		{
			const char *reason = g_why == ccd_pick::NoLock::SingleCache ? "this CPU has one L3 cache (one CCD), so there is nothing to lock"
				: g_why == ccd_pick::NoLock::SameSize ? "no CCD has a larger (3D V-Cache) L3, so the game keeps every core"
				: "the 3D V-Cache CCD is outside processor group 0; left alone";
			set_status(Feature::CpuLock, State::Off, reason);
			return;
		}
		DWORD_PTR process = 0, system = 0;
		if (!GetProcessAffinityMask(GetCurrentProcess(), &process, &system))
			return;
		if (process != static_cast<DWORD_PTR>(g_choice->mask))
		{
			if (!SetProcessAffinityMask(GetCurrentProcess(), static_cast<DWORD_PTR>(g_choice->mask)))
			{
				set_status(Feature::CpuLock, State::Error, "Windows refused the CPU lock (error " + std::to_string(GetLastError()) + ")");
				return;
			}
			if (g_applied)
				log(LogLevel::Info, "CPU lock: the game's CPU affinity had been changed; locked to the 3D V-Cache CCD again");
		}
		g_applied = true;
		set_status(Feature::CpuLock, State::Ok, describe(*g_choice));
	}

	void apply_at_startup()
	{
		evaluate();
	}

	void tick()
	{
		static ULONGLONG s_next = 0;
		const ULONGLONG now = GetTickCount64();
		if (now < s_next)
			return;
		s_next = now + 10000;
		evaluate();
	}
}
