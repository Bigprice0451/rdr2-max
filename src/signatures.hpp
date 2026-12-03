// Code signatures for the black-bar switches in RDR2.exe (see letterbox.hpp
// for what they are and where they come from). Kept in their own header so
// the unit tests can check that they parse.
#pragma once

#include <cstddef>
#include <cstdint>

namespace rdr2max::signatures
{
	struct ByteSwitch
	{
		const char *name;
		const char *pattern;
		size_t immediate_offset; // offset of the imm8 inside the match
		uint8_t original;
		uint8_t patched;
	};

	inline constexpr ByteSwitch kLetterboxSwitches[] = {
		// mov byte ptr [rip+x], 01 ; ja +7 ; mov [rip+y], dil   (RDR2FullFrame)
		{ "letterbox enable", "C6 05 ? ? ? ? 01 77 07 40 88 3D ? ? ? ?", 6, 0x01, 0x00 },
		// mov byte ptr [rip+x], 0FFh ; movaps xmm6, [rsp+60h]   (rdr2-ultrawide-proper-black-bar-fix)
		{ "letterbox alpha", "C6 05 ? ? ? ? FF 0F 28 74 24 60", 6, 0xFF, 0x00 },
	};
}
