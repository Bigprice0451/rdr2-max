// Writing small patches into the running game's code (Windows only).
//
// Shared by the features that redirect one game instruction to code of ours
// (cloth_rate.cpp since 1.5.14, intro_skip.cpp since 1.5.17), so both use the
// same two careful steps:
//
//   allocate_near   reserves one RWX page within +-2 GB of a game address, so
//                   a 5-byte `jmp/call rel32` from the game can reach it.
//   swap_atomically replaces a few bytes of game code with ONE locked
//                   compare-exchange of the aligned 8- or 16-byte block that
//                   holds them, so a game thread executing that code at the
//                   same moment sees either the old or the new instruction,
//                   never half of each. It only writes if the bytes are still
//                   exactly `expected`.
#pragma once

#include <cstddef>
#include <cstdint>

namespace rdr2max::code_patch
{
	// nullptr if no free page is in reach. The page is never freed: the game
	// may jump into it until the process exits.
	uint8_t *allocate_near(uintptr_t target);

	// `length` bytes at `site`: `expected` -> `wanted`. False if the bytes
	// differ from `expected`, the span crosses a 16-byte boundary (see
	// cloth_patch::atomic_window), or the memory can't be made writable.
	bool swap_atomically(uintptr_t site, const uint8_t *expected, const uint8_t *wanted, size_t length);
}
