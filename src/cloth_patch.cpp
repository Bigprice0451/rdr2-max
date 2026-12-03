#include "cloth_patch.hpp"
#include <algorithm>
#include <cstring>

namespace rdr2max::cloth_patch
{
	namespace
	{
		void put32(std::vector<uint8_t> &out, size_t at, uint32_t value)
		{
			for (int i = 0; i < 4; ++i)
				out[at + i] = static_cast<uint8_t>(value >> (8 * i));
		}

		// rel32 for an instruction whose displacement field ends `tail` bytes
		// before the next instruction (tail = immediate bytes after it).
		std::optional<int32_t> rel32(uint64_t next_instruction, uint64_t target)
		{
			const int64_t delta = static_cast<int64_t>(target - next_instruction);
			if (delta < INT32_MIN || delta > INT32_MAX)
				return std::nullopt;
			return static_cast<int32_t>(delta);
		}
	}

	std::optional<int32_t> reset_field_offset(const uint8_t *bytes)
	{
		// C7 80 <disp32> CF CC CC 3C
		static constexpr uint8_t kImmediate[4] = { 0xCF, 0xCC, 0xCC, 0x3C };
		if (bytes[0] != 0xC7 || bytes[1] != 0x80 || std::memcmp(bytes + 6, kImmediate, 4) != 0)
			return std::nullopt;
		int32_t disp = 0;
		std::memcpy(&disp, bytes + 2, 4);
		if (disp <= 0 || disp > 0x10000) // a field of a cloth instance, not anything else
			return std::nullopt;
		return disp;
	}

	std::optional<std::array<uint8_t, kJumpLength>> encode_jump(uint64_t from, uint64_t to)
	{
		const auto rel = rel32(from + kJumpLength, to);
		if (!rel)
			return std::nullopt;
		std::array<uint8_t, kJumpLength> out { 0xE9 };
		std::memcpy(out.data() + 1, &*rel, 4);
		return out;
	}

	std::optional<std::vector<uint8_t>> build_cave(uint64_t cave, uint64_t back, const uint8_t (&original_reset)[kResetLength], bool enabled)
	{
		const auto field = reset_field_offset(original_reset);
		if (!field)
			return std::nullopt;

		// Code (offsets in hex):
		//   00  80 3D <rel32 enabled> 00      cmp byte ptr [rip+enabled], 0
		//   07  74 1E                         je  27 (stock path)
		//   09  F3 0F 58 05 <rel32 step>      addss xmm0, [rip+step]   ; left + 1/60
		//   11  F3 0F 5F 05 <rel32 zero>      maxss xmm0, [rip+zero]   ; never negative (NaN -> 0)
		//   19  F3 0F 11 80 <field>           movss [rax+field], xmm0
		//   21  E9 <rel32 back>               jmp back
		//   26  CC                            (never executed)
		//   27  <original 10-byte reset>      mov dword ptr [rax+field], 0.025f
		//   31  E9 <rel32 back>               jmp back
		//   40  enabled byte, 44 step float, 48 zero float
		// xmm0 holds "countdown - frame time" on entry: the game computed it
		// just before branching to the reset. Only xmm0 and flags change,
		// exactly like the original path (which leaves xmm0 as it was; the
		// game does not read xmm0 or the flags after this point).
		std::vector<uint8_t> out(kCaveSize, 0xCC);
		const uint8_t head[] = { 0x80, 0x3D, 0, 0, 0, 0, 0x00, 0x74, 0x1E };
		std::copy(std::begin(head), std::end(head), out.begin());
		const uint8_t add[] = { 0xF3, 0x0F, 0x58, 0x05 };
		std::copy(std::begin(add), std::end(add), out.begin() + 0x09);
		const uint8_t max[] = { 0xF3, 0x0F, 0x5F, 0x05 };
		std::copy(std::begin(max), std::end(max), out.begin() + 0x11);
		const uint8_t store[] = { 0xF3, 0x0F, 0x11, 0x80 };
		std::copy(std::begin(store), std::end(store), out.begin() + 0x19);
		put32(out, 0x1D, static_cast<uint32_t>(*field));
		out[0x21] = 0xE9;
		std::copy(std::begin(original_reset), std::end(original_reset), out.begin() + 0x27);
		out[0x31] = 0xE9;

		// cmp has an imm8 after its displacement, so its next instruction is 7.
		const auto rel_enabled = rel32(cave + 0x07, cave + kCaveEnabledOffset);
		const auto rel_step = rel32(cave + 0x11, cave + kCaveStepOffset);
		const auto rel_zero = rel32(cave + 0x19, cave + kCaveZeroOffset);
		const auto rel_back1 = rel32(cave + 0x26, back);
		const auto rel_back2 = rel32(cave + 0x36, back);
		if (!rel_enabled || !rel_step || !rel_zero || !rel_back1 || !rel_back2)
			return std::nullopt;
		put32(out, 0x02, static_cast<uint32_t>(*rel_enabled));
		put32(out, 0x0D, static_cast<uint32_t>(*rel_step));
		put32(out, 0x15, static_cast<uint32_t>(*rel_zero));
		put32(out, 0x22, static_cast<uint32_t>(*rel_back1));
		put32(out, 0x32, static_cast<uint32_t>(*rel_back2));

		std::fill(out.begin() + kCaveEnabledOffset, out.end(), 0);
		out[kCaveEnabledOffset] = enabled ? 1 : 0;
		const float step = kStepSeconds;
		uint32_t step_bits = 0;
		std::memcpy(&step_bits, &step, 4);
		put32(out, kCaveStepOffset, step_bits);
		put32(out, kCaveZeroOffset, 0); // +0.0f
		return out;
	}

	std::optional<AtomicWindow> atomic_window(uint64_t address, size_t length)
	{
		for (const size_t size : { size_t(8), size_t(16) })
		{
			const uint64_t start = address & ~static_cast<uint64_t>(size - 1);
			if (address + length <= start + size)
				return AtomicWindow { start, size };
		}
		return std::nullopt;
	}

	int model_steps(double fps, double seconds, bool patched)
	{
		// float, like the game.
		const float frame = static_cast<float>(1.0 / fps);
		float countdown = kStockInterval; // what a new instance starts with does not matter over time
		int steps = 0;
		const int frames = static_cast<int>(fps * seconds + 0.5);
		for (int i = 0; i < frames; ++i)
		{
			const float left = countdown - frame;
			if (left > 0.0f)
			{
				countdown = left;
				continue;
			}
			countdown = patched ? std::max(left + kStepSeconds, 0.0f) : kStockInterval;
			++steps;
		}
		return steps;
	}
}
