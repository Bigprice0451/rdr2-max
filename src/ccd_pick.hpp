// Which CCD to lock RDR2 to on a dual-CCD Ryzen X3D (1.5.9, owner's request
// "ensure x3d ccd lock"). Portable and unit-tested; cpu_affinity.cpp feeds it
// Windows' cache topology and applies the result.
//
// On the 7950X3D / 7900X3D / 9950X3D / 9900X3D only one CCD has the stacked
// 3D V-Cache: its L3 is three times the other's (96 MB vs 32 MB). Games run
// best with every thread on that CCD, because crossing to the other CCD
// costs cache and latency. Windows reports one L3 cache per CCD with the
// logical processors that share it, so the X3D CCD is the L3 that is clearly
// bigger than every other. Single-CCD chips (7800X3D, 9800X3D), chips whose
// CCDs are all the same, and anything else get no lock.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace rdr2max::ccd_pick
{
	struct L3
	{
		uint64_t size_bytes = 0;
		uint16_t group = 0;  // processor group
		uint64_t mask = 0;   // logical processors in that group sharing this L3
	};

	struct Choice
	{
		uint64_t mask = 0;   // processor group 0 mask to lock the game to
		uint64_t size_bytes = 0;
	};

	// Why there is no choice, for the status line.
	enum class NoLock { None, SingleCache, SameSize, OtherGroup };

	// The X3D CCD: the largest L3, at least 1.5x every other L3, in processor
	// group 0 (every desktop Ryzen has at most 64 logical processors).
	std::optional<Choice> pick(const std::vector<L3> &caches, NoLock *why = nullptr);

	int count_bits(uint64_t mask);
}
