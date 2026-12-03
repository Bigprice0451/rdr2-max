// "Skip intro videos": the portable half (signature, machine code, rules).
//
// What the game does (RDR2.exe 1.0.1491.50, reverse engineered from a memory
// snapshot of the running game, December 2026):
//
//   The startup sequence (Rockstar logo, legal screens, then the landing page
//   with Story / Online) is a data-driven UI flow ("boot_flow"). Its videos are
//   Bink 2 movies shown by a UI element (uiBinkMovieDisplayBehavior). Every
//   Bink movie the game plays, UI or not, is opened by ONE function (the
//   game's Bink movie wrapper), which builds an open-parameters struct whose
//   first 256 bytes are the movie's path ("common:/movies/<name>"), loads the
//   file into memory, then calls bink2w64.dll!BinkOpenWithOptions:
//
//       test rsi,rsi ; lea rdx,[rsp+40] ; mov rcx,rdi ; mov r8d,ebp
//       cmovne rcx,rsi                  ; rcx = in-memory file, else the path
//       call [BinkOpenWithOptions]      ; <- the call we redirect
//       mov [rbx+8],rax ; test rax,rax ; je ...
//
//   rdi holds the parameters struct (so its path) at that call. Right after
//   it the wrapper reads HBINK->Frames (offset 8, a public field of Bink's
//   BINK struct) as the movie's end frame, and its per-frame update marks the
//   movie finished once Bink has shown that frame. The UI flow then moves on
//   to its next screen, exactly as when a movie ends normally.
//
// What the feature does: the 6-byte `call [slot]` becomes `call stub; nop`.
// The stub (in a page we allocate within 2 GB) does `mov r9, rdi` (Bink's
// call uses only rcx, rdx, r8, so r9 is free to carry the path) and jumps to
// intro_skip.cpp's hook, which calls the real BinkOpenWithOptions and, for a
// startup video, sets the new movie's Frames to 1: the game shows one frame
// and treats the movie as finished. Nothing in the game's code changes apart
// from that one call, and it is put back once the startup is over.
//
// Which videos: only while the game is starting (until the landing page's
// own background video opens, or 3 minutes after the add-on loads), and never
// the landing page background ("RDR2_Launch_Standalone_*") or effect videos
// ("/effects/" in the path, e.g. weather). Every movie opened in that window
// is logged with its path, skipped or not.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace rdr2max::intro_skip_rules
{
	// From `test rsi,rsi` to the `je` after the call; fixed register choices,
	// wildcard stack offset, RIP displacement and struct offset.
	inline constexpr const char *kSignature =
		"48 85 F6 48 8D 54 24 ? 48 8B CF 44 8B C5 48 0F 45 CE FF 15 ? ? ? ? 48 89 43 ? 48 85 C0 0F 84";
	inline constexpr size_t kCallOffset = 18; // `FF 15 disp32` inside a match
	inline constexpr size_t kCallLength = 6;

	// The RIP displacement of `call qword ptr [rip+disp32]`, or nullopt if
	// `bytes` is not that instruction.
	std::optional<int32_t> call_slot_displacement(const uint8_t *bytes);

	// `call rel32` from `from` to `to`, padded with a NOP to kCallLength.
	std::optional<std::array<uint8_t, kCallLength>> encode_call(uint64_t from, uint64_t to);

	// mov r9, rdi ; mov rax, hook ; jmp rax
	inline constexpr size_t kStubSize = 15;
	std::array<uint8_t, kStubSize> build_stub(uint64_t hook);

	// True for a printable movie path such as "common:/movies/x": it must end
	// within `max` bytes and contain ':' or '/'. `text` must be readable for
	// `max` bytes (the caller checks).
	bool looks_like_path(const char *text, size_t max);

	// Startup videos to skip: everything except the landing page's background
	// video and effect videos (case-insensitive).
	bool is_landing_video(std::string_view path);
	bool should_skip(std::string_view path);

	// The startup window: open from the add-on's start until the landing
	// page's video opens or kMaxStartupMs has passed.
	inline constexpr uint64_t kMaxStartupMs = 3 * 60 * 1000;
	class StartupWindow
	{
	public:
		void start(uint64_t now_ms) { m_start = now_ms; m_started = true; }
		void close() { m_closed = true; }
		bool open(uint64_t now_ms) const { return m_started && !m_closed && now_ms - m_start < kMaxStartupMs; }
	private:
		uint64_t m_start = 0;
		bool m_started = false;
		bool m_closed = false;
	};

	// Frames value written into a skipped movie; Bink shows frame 1, the
	// wrapper sees its end frame reached and the flow continues.
	inline constexpr uint32_t kSkippedFrames = 1;
	// A real movie's frame count, for a sanity check before writing.
	inline bool plausible_frame_count(uint32_t frames) { return frames >= 2 && frames <= 10'000'000; }
}
