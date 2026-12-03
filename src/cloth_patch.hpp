// "Smooth cloth physics (60 Hz)": the portable half (machine code and maths).
//
// What the game does (RDR2.exe 1.0.1491.x, found by reverse engineering a
// memory snapshot of the running game, December 2026):
//
//   Every frame, the cloth manager walks its cloth instances (hanging laundry,
//   flags, tents, rifle straps, ...). With its throttle switch on (it is, in
//   the shipped game) each instance keeps a countdown at instance+0x218:
//
//       left = countdown - frame_time
//       if (left > 0) { countdown = left;  skip the simulation this frame }
//       else          { countdown = 0.025; simulate one step }        <- reset
//
//   One simulation step is a Verlet step with a FIXED time step of 1/60 s
//   (the only use of that constant in the game is the integrator), so the
//   cloth's motion per step does not depend on how often steps run.
//
//   Because the countdown is *reset* to 25 ms instead of carrying the
//   remainder, the real rate depends on the frame rate and lands well below
//   40 Hz: 30 steps/s at 60 fps, 30 at 92 fps, 40 at 120 fps, 36 at 144 fps.
//
// What the patch does: the reset becomes "carry the remainder, one step per
// 1/60 s":
//
//       else { countdown = max(left + 1/60, 0); simulate one step }
//
//   That is a fixed-rate accumulator: at any frame rate of 60 fps or more the
//   cloth gets exactly 60 steps per second on average, i.e. 60 x 1/60 s of
//   cloth time per real second, which is real time. It can never run faster
//   than real time: at most one step happens per frame, and a step is only
//   allowed after 1/60 s of real time has built up. Below 60 fps every frame
//   steps (stock steps only every other frame between 40 and 60 fps), so it
//   is never slower or choppier than stock.
//
// How: one 5-byte `jmp` replaces the 10-byte reset instruction
// (`mov dword ptr [rax+0x218], 0x3CCCCCCF`) and goes to a small piece of code
// ("cave") in memory we allocate within +-2 GB of the game. The cave starts
// with an on/off byte that the overlay flips, so the toggle is live: when off
// the cave runs the game's original reset instruction (copied byte for
// byte), which is exactly the stock behaviour.
//
// This file only builds bytes and does arithmetic, so it is unit tested on
// the build machine (the test even executes the cave on x86-64 Linux);
// cloth_rate.cpp does the Windows side (finding the code, memory, writing).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace rdr2max::cloth_patch
{
	// The throttle code, from loading the frame time to the reset. Register
	// choices and instruction forms are fixed; RIP displacements, jump
	// distances and the instance field offset are wildcards. If a game update
	// changes any of the fixed bytes the feature reports "not found" instead
	// of guessing.
	//   movss xmm1,[frame_time] ; comiss xmm1,[0.0015] ; jae ; movss xmm1,[alt_time]
	//   mov rax,[r14] ; movss xmm0,[rax+countdown] ; subss xmm0,xmm1 ; comiss xmm0,[0.0]
	//   jbe reset ; movss [rax+countdown],xmm0 ; lock or [rdi+flags],0x100000 (skip)
	//   jmp after ; reset: mov dword [rax+countdown],0x3CCCCCCF (0.025f)
	inline constexpr const char *kSignature =
		"F3 0F 10 0D ? ? ? ? 0F 2F 0D ? ? ? ? 73 ? F3 0F 10 0D ? ? ? ? "
		"49 8B 06 F3 0F 10 80 ? ? ? ? F3 0F 5C C1 0F 2F 05 ? ? ? ? 76 ? "
		"F3 0F 11 80 ? ? ? ? F0 81 8F ? ? ? ? 00 00 10 00 EB ? "
		"C7 80 ? ? ? ? CF CC CC 3C";
	inline constexpr size_t kSignatureLength = 80;
	// Offset of the 10-byte reset instruction inside a match.
	inline constexpr size_t kResetOffset = 70;
	inline constexpr size_t kResetLength = 10;
	inline constexpr size_t kJumpLength = 5;

	// The stock reset value (25 ms; the game's immediate is 0x3CCCCCCF, a hair
	// above 0.025f, which does not matter for the model) and the step the patch allows (1/60 s, the
	// integrator's own fixed time step).
	inline constexpr float kStockInterval = 0.025f;
	inline constexpr float kStepSeconds = 1.0f / 60.0f;

	// Checks that `bytes` is the stock reset `mov dword ptr [rax+disp32],
	// 0x3CCCCCCF` and returns disp32 (the countdown field offset).
	std::optional<int32_t> reset_field_offset(const uint8_t *bytes);

	// Layout of the cave (bytes, then data).
	inline constexpr size_t kCaveEnabledOffset = 0x40; // uint8_t: 1 = 60 Hz, 0 = stock
	inline constexpr size_t kCaveStepOffset = 0x44;    // float 1/60
	inline constexpr size_t kCaveZeroOffset = 0x48;    // float 0
	inline constexpr size_t kCaveSize = 0x50;

	// Builds the cave for an instance field at `field_offset`, placed at
	// address `cave`, returning to `back` (the instruction after the reset).
	// `original_reset` is copied as the "off" path. Returns nullopt if `back`
	// is out of rel32 range of the cave.
	std::optional<std::vector<uint8_t>> build_cave(uint64_t cave, uint64_t back, const uint8_t (&original_reset)[kResetLength], bool enabled);

	// `jmp rel32` from `from` to `to`; nullopt when out of range.
	std::optional<std::array<uint8_t, kJumpLength>> encode_jump(uint64_t from, uint64_t to);

	// The jump is written with one atomic compare-exchange so a game thread
	// running this code at that moment sees either the old or the new
	// instruction, never half of each. That needs the 5 bytes inside one
	// naturally aligned 8- or 16-byte block (on x64 an aligned locked
	// exchange of that size is a single access).
	struct AtomicWindow
	{
		uint64_t start; // aligned address
		size_t size;    // 8 or 16
	};
	std::optional<AtomicWindow> atomic_window(uint64_t address, size_t length);

	// The steps a cloth gets in `seconds` of play at `fps`, with the stock
	// reset or the patched carry (a model of the two code paths above, used
	// by the tests and the documentation numbers).
	int model_steps(double fps, double seconds, bool patched);
}
