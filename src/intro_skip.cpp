#include "intro_skip.hpp"
#include "code_patch.hpp"
#include "code_scan.hpp"
#include "intro_skip_rules.hpp"
#include "options.hpp"
#include "pattern.hpp"
#include "status.hpp"
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace rdr2max::intro_skip
{
	namespace
	{
		namespace r = intro_skip_rules;

		using BinkOpenFn = void *(*)(const void *source, void *open_options, uint32_t flags);

		enum class Phase { Idle, Searching, Installed, Done, Failed };

		std::mutex g_mutex; // guards everything below except the atomics
		Phase g_phase = Phase::Idle;
		std::string g_message;
		code_scan::Module g_module;
		bool g_is_rdr2 = false;
		ULONGLONG g_started_at = 0;
		r::StartupWindow g_window;
		uintptr_t g_site = 0;
		uint8_t g_original[r::kCallLength] {};
		std::array<uint8_t, r::kCallLength> g_call {};
		int g_skipped = 0;
		int g_played = 0;
		std::string g_skipped_names;

		std::atomic<BinkOpenFn> g_real { nullptr };
		std::atomic<bool> g_window_open { false };

		std::string rva_text(uintptr_t address)
		{
			char text[32];
			std::snprintf(text, sizeof(text), "RDR2.exe+0x%llx", static_cast<unsigned long long>(address - g_module.base));
			return text;
		}

		// The parameters struct is the caller's; make sure all of the path's
		// 256 bytes can be read before looking at them.
		bool readable(const void *address, size_t size)
		{
			const auto *p = static_cast<const uint8_t *>(address);
			for (const uint8_t *at : { p, p + size - 1 })
			{
				MEMORY_BASIC_INFORMATION info {};
				if (VirtualQuery(at, &info, sizeof(info)) != sizeof(info) || info.State != MEM_COMMIT ||
					(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
					PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
					return false;
			}
			return true;
		}

		// Runs on the game thread that opens the movie, in place of its call to
		// BinkOpenWithOptions (the stub put the parameters struct, whose first
		// 256 bytes are the path, in the fourth argument).
		void *open_hook(const void *source, void *open_options, uint32_t flags, const char *path)
		{
			void *const bink = g_real.load()(source, open_options, flags);
			if (!g_window_open.load())
				return bink;

			constexpr size_t kPathBytes = 256;
			std::string name = "(unknown)";
			if (path != nullptr && readable(path, kPathBytes) && r::looks_like_path(path, kPathBytes))
				name = path;

			const std::lock_guard<std::mutex> lock(g_mutex);
			if (r::is_landing_video(name))
			{
				g_window.close();
				g_window_open = false;
				log(LogLevel::Info, "Intro skip: startup finished (landing page video " + name + ")");
				return bink;
			}
			uint32_t *const frames = bink != nullptr ? reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(bink) + 8) : nullptr;
			if (frames && options().skip_intro_videos.load() && r::should_skip(name) && r::plausible_frame_count(*frames))
			{
				*frames = r::kSkippedFrames;
				++g_skipped;
				g_skipped_names += (g_skipped_names.empty() ? "" : ", ") + name;
				log(LogLevel::Info, "Intro skip: skipped " + name);
			}
			else
			{
				++g_played;
				log(LogLevel::Info, "Intro skip: played " + name + (bink ? "" : " (the game could not open it)"));
			}
			return bink;
		}

		void fail(const std::string &reason)
		{
			g_phase = Phase::Failed;
			g_message = reason;
			log(LogLevel::Warning, "Intro skip: " + reason);
		}

		void install(uintptr_t match)
		{
			g_site = match + r::kCallOffset;
			std::memcpy(g_original, reinterpret_cast<const void *>(g_site), r::kCallLength);
			const auto displacement = r::call_slot_displacement(g_original);
			if (!displacement)
				return fail("the movie code at " + rva_text(g_site) + " is not what this version expects; leaving it alone");

			// The call must go through RDR2's import of bink2w64.dll's
			// BinkOpenWithOptions; anything else means the signature found the
			// wrong code.
			const auto slot = reinterpret_cast<void *const *>(g_site + r::kCallLength + *displacement);
			const HMODULE bink = GetModuleHandleW(L"bink2w64.dll");
			void *const expected = bink ? reinterpret_cast<void *>(GetProcAddress(bink, "BinkOpenWithOptions")) : nullptr;
			if (expected == nullptr || *slot != expected)
				return fail("the movie call at " + rva_text(g_site) + " does not go to Bink's BinkOpenWithOptions; leaving it alone");
			g_real = reinterpret_cast<BinkOpenFn>(expected);

			uint8_t *const stub = code_patch::allocate_near(g_site);
			if (stub == nullptr)
				return fail("could not reserve memory near the game for the patch");
			const auto bytes = r::build_stub(reinterpret_cast<uint64_t>(&open_hook));
			std::memcpy(stub, bytes.data(), bytes.size());
			FlushInstructionCache(GetCurrentProcess(), stub, bytes.size());
			const auto call = r::encode_call(g_site, reinterpret_cast<uintptr_t>(stub));
			if (!call)
				return fail("the patch memory is out of call range");
			g_call = *call;

			g_window_open = true; // before the swap: the hook must see the window from its first call
			if (!code_patch::swap_atomically(g_site, g_original, g_call.data(), r::kCallLength))
			{
				g_window_open = false;
				return fail("could not write the movie patch (the code is not safely patchable in this game version)");
			}
			g_phase = Phase::Installed;
			log(LogLevel::Info, "Intro skip: watching the game's movie call at " + rva_text(g_site));
		}

		void uninstall(const char *why)
		{
			g_window_open = false;
			if (code_patch::swap_atomically(g_site, g_call.data(), g_original, r::kCallLength))
				log(LogLevel::Info, std::string("Intro skip: put the game's movie call back (") + why + ")");
			else
				log(LogLevel::Warning, "Intro skip: the movie call was changed by something else; left as it is");
			g_phase = Phase::Done;
		}

		void report()
		{
			const bool enabled = options().skip_intro_videos.load();
			const std::string count = g_skipped == 1 ? "1 startup video" : std::to_string(g_skipped) + " startup videos";
			switch (g_phase)
			{
			case Phase::Failed:
				set_status(Feature::IntroSkip, enabled ? State::Error : State::Off, enabled ? g_message + ". The intro plays normally." : "off");
				return;
			case Phase::Installed:
				if (g_skipped > 0)
					set_status(Feature::IntroSkip, State::Ok, "skipped " + count + " (" + g_skipped_names + ")");
				else
					set_status(Feature::IntroSkip, enabled ? State::Ok : State::Off, enabled ? "on: waiting for the intro videos" : "off: the intro plays normally");
				return;
			case Phase::Done:
				if (g_skipped > 0)
					set_status(Feature::IntroSkip, State::Ok, "skipped " + count + " this launch (" + g_skipped_names + ")");
				else
					set_status(Feature::IntroSkip, enabled ? State::Warning : State::Off,
						enabled ? "no startup video was skipped this launch (" + std::to_string(g_played) + " played; see the log)" : "off: the intro plays normally");
				return;
			case Phase::Searching:
				set_status(Feature::IntroSkip, State::Working, "finding the game's movie code...");
				return;
			case Phase::Idle:
				set_status(Feature::IntroSkip, State::Off, enabled ? "applies from the next launch" : "off: the intro plays normally");
				return;
			}
		}
	}

	void start()
	{
		const std::lock_guard<std::mutex> lock(g_mutex);
		g_started_at = GetTickCount64();
		g_window.start(g_started_at);
		g_is_rdr2 = code_scan::host_is_rdr2();
		if (g_is_rdr2)
			g_module = code_scan::game_module();
	}

	void tick()
	{
		const std::lock_guard<std::mutex> lock(g_mutex);
		if (!g_is_rdr2)
		{
			set_status(Feature::IntroSkip, State::Off, "host is not RDR2.exe; not touching it");
			return;
		}
		const ULONGLONG now = GetTickCount64();
		const bool startup = g_window.open(now);

		// Only worth installing while the game is still starting, and only if
		// the option is on then (it is read live by the hook afterwards).
		if ((g_phase == Phase::Idle || g_phase == Phase::Searching) && startup && options().skip_intro_videos.load())
		{
			g_phase = Phase::Searching;
			static const pattern::Pattern kPattern = *pattern::parse(r::kSignature); // literal, validated by tests
			const auto hits = code_scan::find(g_module, { kPattern }, 2)[0];
			if (hits.size() > 1)
				fail("the movie code signature matches more than once; leaving the intro alone");
			else if (hits.size() == 1)
				install(hits[0]);
		}
		if (g_phase == Phase::Searching && !startup)
			fail("the movie code was not found while the game started; the add-on needs an updated signature");

		if (g_phase == Phase::Installed && !g_window_open.load())
			uninstall("the landing page is up");
		else if (g_phase == Phase::Installed && !startup)
		{
			g_window.close();
			uninstall("3 minutes since launch");
		}
		report();
	}
}
