// Finds byte signatures in RDR2.exe's executable memory (Windows only).
//
// Shared by the features that patch game code (letterbox.cpp, cloth_rate.cpp).
// The game's code is decrypted while it starts (anti-tamper), so callers scan
// again every few seconds until their signature appears.
#pragma once

#include "pattern.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rdr2max::code_scan
{
	struct Module
	{
		uintptr_t base = 0;
		size_t size = 0;
	};

	// The game's own module (the process exe) and whether it is RDR2.exe.
	Module game_module();
	bool host_is_rdr2();

	// For each pattern, the addresses of its first `max_matches` matches in the
	// readable executable regions of `module`. Each region is copied with
	// ReadProcessMemory first: that fails cleanly if the anti-tamper code
	// changes a page's protection while it is read.
	std::vector<std::vector<uintptr_t>> find(const Module &module, const std::vector<pattern::Pattern> &patterns, size_t max_matches);
}
