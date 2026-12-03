#include "cloth_rate.hpp"
#include "cloth_patch.hpp"
#include "code_patch.hpp"
#include "code_scan.hpp"
#include "options.hpp"
#include "pattern.hpp"
#include "status.hpp"
#include <windows.h>
#include <array>
#include <atomic>
#include <string>
#include <cstdio>
#include <cstring>

namespace rdr2max::cloth_rate
{
	namespace
	{
		constexpr DWORD kScanIntervalMs = 2000;
		constexpr DWORD kGiveUpAfterMs = 10 * 60 * 1000;
		constexpr DWORD kVerifyIntervalMs = 1000;
		constexpr int kMaxReinstalls = 20;

		enum class Phase { Idle, Searching, Installed, NotFound, Failed };

		bool g_initialized = false;
		bool g_is_rdr2 = false;
		code_scan::Module g_module;
		Phase g_phase = Phase::Idle;
		std::string g_fail_reason;
		ULONGLONG g_first_scan = 0;
		ULONGLONG g_last_scan = 0;
		ULONGLONG g_last_verify = 0;
		int g_reinstalls = 0;

		uintptr_t g_site = 0;                       // the reset instruction
		uint8_t g_original[cloth_patch::kResetLength] {};
		std::array<uint8_t, cloth_patch::kJumpLength> g_jump {};
		uint8_t *g_cave = nullptr;
		std::atomic<volatile uint8_t *> g_enabled_byte { nullptr };

		std::string rva_text(uintptr_t address)
		{
			char text[32];
			std::snprintf(text, sizeof(text), "RDR2.exe+0x%llx", static_cast<unsigned long long>(address - g_module.base));
			return text;
		}

		void fail(Phase phase, const std::string &reason)
		{
			g_phase = phase;
			g_fail_reason = reason;
			log(LogLevel::Warning, "Cloth 60 Hz: " + reason);
		}

		void install(uintptr_t match)
		{
			g_site = match + cloth_patch::kResetOffset;
			std::memcpy(g_original, reinterpret_cast<const void *>(g_site), cloth_patch::kResetLength);
			if (!cloth_patch::reset_field_offset(g_original))
				return fail(Phase::Failed, "the cloth timer code at " + rva_text(g_site) + " is not what this version expects; leaving it alone");
			if (!cloth_patch::atomic_window(g_site, cloth_patch::kJumpLength))
				return fail(Phase::Failed, "the cloth timer code cannot be patched safely while the game runs in this game version");

			g_cave = code_patch::allocate_near(g_site);
			if (g_cave == nullptr)
				return fail(Phase::Failed, "could not reserve memory near the game for the patch");

			const uintptr_t back = g_site + cloth_patch::kResetLength;
			const auto cave = cloth_patch::build_cave(reinterpret_cast<uintptr_t>(g_cave), back, g_original, options().cloth_60hz.load());
			const auto jump = cloth_patch::encode_jump(g_site, reinterpret_cast<uintptr_t>(g_cave));
			if (!cave || !jump)
				return fail(Phase::Failed, "the patch memory is out of jump range");
			std::memcpy(g_cave, cave->data(), cave->size());
			FlushInstructionCache(GetCurrentProcess(), g_cave, cave->size());
			g_jump = *jump;

			if (!code_patch::swap_atomically(g_site, g_original, g_jump.data(), cloth_patch::kJumpLength))
				return fail(Phase::Failed, "could not write the cloth timer patch");

			g_enabled_byte = g_cave + cloth_patch::kCaveEnabledOffset;
			g_phase = Phase::Installed;
			log(LogLevel::Info, "Cloth 60 Hz: patched the cloth timer at " + rva_text(g_site));
		}

		void scan()
		{
			static const pattern::Pattern kPattern = *pattern::parse(cloth_patch::kSignature); // literal, validated by tests
			const auto hits = code_scan::find(g_module, { kPattern }, 2)[0];
			if (hits.size() > 1)
				return fail(Phase::NotFound, "the cloth timer signature matches more than once; leaving the game's timing");
			if (hits.size() == 1)
				install(hits[0]);
		}

		void verify()
		{
			uint8_t now[cloth_patch::kJumpLength];
			std::memcpy(now, reinterpret_cast<const void *>(g_site), sizeof(now));
			if (std::memcmp(now, g_jump.data(), sizeof(now)) == 0)
				return;
			if (std::memcmp(now, g_original, sizeof(now)) == 0 && g_reinstalls < kMaxReinstalls)
			{
				++g_reinstalls;
				if (code_patch::swap_atomically(g_site, g_original, g_jump.data(), cloth_patch::kJumpLength))
					log(LogLevel::Info, "Cloth 60 Hz: the game restored its cloth timer; patched it again");
				return;
			}
			// Unknown bytes, or the game keeps restoring it: stop touching it.
			*g_enabled_byte.load() = 0;
			g_enabled_byte = nullptr;
			fail(Phase::Failed, "something else changed the cloth timer code; the patch is switched off for this run");
		}

		void report(bool enabled)
		{
			switch (g_phase)
			{
			case Phase::Installed:
				if (enabled)
					set_status(Feature::Cloth, State::Ok, "on: cloth physics run at 60 updates a second, in real time");
				else
					set_status(Feature::Cloth, State::Off, "off: the game's own cloth timing (30 to 40 updates a second)");
				return;
			case Phase::Failed:
			case Phase::NotFound:
				set_status(Feature::Cloth, enabled ? State::Error : State::Off,
					enabled ? g_fail_reason + ". Cloth keeps the game's timing." : "off");
				return;
			case Phase::Searching:
				if (enabled)
				{
					set_status(Feature::Cloth, State::Working, "finding the game's cloth timer (its code is decrypted while the game starts)...");
					return;
				}
				[[fallthrough]];
			case Phase::Idle:
				set_status(Feature::Cloth, State::Off, "off: the game's own cloth timing (30 to 40 updates a second)");
				return;
			}
		}
	}

	void set_enabled_live(bool enabled)
	{
		if (volatile uint8_t *byte = g_enabled_byte.load())
			*byte = enabled ? 1 : 0;
	}

	void tick()
	{
		if (!g_initialized)
		{
			g_initialized = true;
			g_is_rdr2 = code_scan::host_is_rdr2();
			if (g_is_rdr2)
				g_module = code_scan::game_module();
			else
				set_status(Feature::Cloth, State::Off, "host is not RDR2.exe; not touching it");
		}
		if (!g_is_rdr2)
			return;

		const bool enabled = options().cloth_60hz.load();
		const ULONGLONG now = GetTickCount64();

		if (enabled && (g_phase == Phase::Idle || g_phase == Phase::Searching) && now - g_last_scan >= kScanIntervalMs)
		{
			if (g_first_scan == 0)
				g_first_scan = now;
			g_phase = Phase::Searching;
			g_last_scan = now;
			scan();
			if (g_phase == Phase::Searching && now - g_first_scan >= kGiveUpAfterMs)
				fail(Phase::NotFound, "the cloth timer code was not found in this game version; the add-on needs an updated signature");
		}

		if (g_phase == Phase::Installed)
		{
			set_enabled_live(enabled);
			if (now - g_last_verify >= kVerifyIntervalMs)
			{
				g_last_verify = now;
				verify();
			}
		}

		report(enabled);
	}
}
