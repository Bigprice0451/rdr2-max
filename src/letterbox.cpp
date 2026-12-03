#include "letterbox.hpp"
#include "code_scan.hpp"
#include "options.hpp"
#include "pattern.hpp"
#include "signatures.hpp"
#include "status.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace rdr2max::letterbox
{
	namespace
	{
		struct Site
		{
			const signatures::ByteSwitch *signature;

			// Resolved at runtime.
			uintptr_t immediate_address = 0;
			bool resolved = false;
			bool failed = false; // ambiguous or unexpected byte: never touched
			bool is_patched = false;
			bool patched_by_us = false; // to tell "the game undid our patch" apart
			int restores_seen = 0;
		};

		Site g_sites[] = {
			{ &signatures::kLetterboxSwitches[0] },
			{ &signatures::kLetterboxSwitches[1] },
		};
		static_assert(std::size(g_sites) == std::size(signatures::kLetterboxSwitches));

		// The game's code is decrypted at runtime (anti-tamper), so the
		// signatures may only appear some time after start. Keep looking for a
		// while before declaring them missing.
		constexpr DWORD kScanIntervalMs = 2000;
		constexpr DWORD kGiveUpAfterMs = 10 * 60 * 1000;
		constexpr DWORD kVerifyIntervalMs = 1000;

		bool g_initialized = false;
		bool g_is_rdr2 = false;
		uintptr_t g_module_base = 0;
		size_t g_module_size = 0;
		ULONGLONG g_first_scan = 0;
		ULONGLONG g_last_scan = 0;
		ULONGLONG g_last_verify = 0;
		bool g_gave_up = false;

		void init()
		{
			g_initialized = true;
			g_is_rdr2 = code_scan::host_is_rdr2();
			if (!g_is_rdr2)
			{
				set_status(Feature::BlackBars, State::Off, "host is " + win::to_utf8(win::file_name(win::module_path(nullptr))) + ", not RDR2.exe; not touching it");
				return;
			}

			const code_scan::Module module = code_scan::game_module();
			g_module_base = module.base;
			g_module_size = module.size;
		}

		// Runs the signatures over RDR2.exe's code (code_scan.hpp).
		void scan()
		{
			std::vector<pattern::Pattern> patterns;
			for (const Site &site : g_sites)
				patterns.push_back(*pattern::parse(site.signature->pattern)); // literals, validated by tests

			const std::vector<std::vector<uintptr_t>> hits = code_scan::find({ g_module_base, g_module_size }, patterns, 2);

			for (size_t i = 0; i < std::size(g_sites); ++i)
			{
				Site &site = g_sites[i];
				if (site.resolved || site.failed)
					continue;
				if (hits[i].size() > 1)
				{
					site.failed = true; // a signature must be unique to be trusted
					log(LogLevel::Warning, std::string("Black bars: signature '") + site.signature->name + "' matches more than once; leaving it alone");
					continue;
				}
				if (hits[i].empty())
					continue;

				const uintptr_t immediate = hits[i][0] + site.signature->immediate_offset;
				const uint8_t current = *reinterpret_cast<const volatile uint8_t *>(immediate);
				if (current != site.signature->original && current != site.signature->patched)
				{
					site.failed = true;
					char text[160];
					std::snprintf(text, sizeof(text), "Black bars: '%s' found at RDR2.exe+0x%llx but its byte is 0x%02X (expected 0x%02X); leaving it alone",
						site.signature->name, static_cast<unsigned long long>(hits[i][0] - g_module_base), current, site.signature->original);
					log(LogLevel::Warning, text);
					continue;
				}

				site.immediate_address = immediate;
				site.resolved = true;
				site.is_patched = current == site.signature->patched;
				char text[128];
				std::snprintf(text, sizeof(text), "Black bars: found '%s' at RDR2.exe+0x%llx", site.signature->name, static_cast<unsigned long long>(hits[i][0] - g_module_base));
				log(LogLevel::Info, text);
			}
		}

		bool write_byte(uintptr_t address, uint8_t value)
		{
			DWORD old_protect = 0;
			if (!VirtualProtect(reinterpret_cast<LPVOID>(address), 1, PAGE_EXECUTE_READWRITE, &old_protect))
				return false;
			*reinterpret_cast<volatile uint8_t *>(address) = value;
			DWORD ignored = 0;
			VirtualProtect(reinterpret_cast<LPVOID>(address), 1, old_protect, &ignored);
			FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(address), 1);
			return true;
		}

		// Brings every resolved site to the wanted state.
		void enforce(bool want_patched)
		{
			for (Site &site : g_sites)
			{
				if (!site.resolved)
					continue;
				const uint8_t wanted = want_patched ? site.signature->patched : site.signature->original;
				const uint8_t current = *reinterpret_cast<const volatile uint8_t *>(site.immediate_address);
				site.is_patched = current == site.signature->patched;
				if (current == wanted)
					continue;
				if (current != site.signature->original && current != site.signature->patched)
				{
					// Someone else changed this byte to something we do not know.
					site.resolved = false;
					site.failed = true;
					log(LogLevel::Warning, std::string("Black bars: '") + site.signature->name + "' was changed to an unknown value by something else; leaving it alone");
					continue;
				}
				if (want_patched && site.patched_by_us && ++site.restores_seen <= 5)
					log(LogLevel::Info, std::string("Black bars: the game restored '") + site.signature->name + "'; patching it again");
				if (!write_byte(site.immediate_address, wanted))
				{
					log(LogLevel::Warning, std::string("Black bars: could not write '") + site.signature->name + "'");
					continue;
				}
				site.is_patched = want_patched;
				site.patched_by_us = want_patched;
			}
		}

		void report(bool enabled)
		{
			int resolved = 0, failed = 0, patched = 0;
			for (const Site &site : g_sites)
			{
				resolved += site.resolved;
				failed += site.failed;
				patched += site.resolved && site.is_patched;
			}

			const int total = static_cast<int>(std::size(g_sites));
			if (!enabled)
				set_status(Feature::BlackBars, State::Off, "off (game draws its bars normally)");
			else if (resolved == 0 && g_gave_up)
				set_status(Feature::BlackBars, State::Error, "code signatures not found in this game version; bars stay on. The addon needs updated signatures.");
			else if (resolved == 0)
				set_status(Feature::BlackBars, State::Working, "searching the game's code (it is decrypted while the game starts)...");
			else if (patched == total)
				set_status(Feature::BlackBars, State::Ok, "removed (both bar switches patched)");
			else
				set_status(Feature::BlackBars, failed || g_gave_up ? State::Warning : State::Working,
					"removed partially: " + std::to_string(patched) + " of " + std::to_string(total) + " bar switches patched" + (g_gave_up || failed ? "; the rest were not found" : ", still searching"));
		}
	}

	void tick()
	{
		if (!g_initialized)
			init();
		if (!g_is_rdr2)
			return;

		const bool enabled = options().remove_black_bars.load();
		const ULONGLONG now = GetTickCount64();

		bool all_settled = true;
		for (const Site &site : g_sites)
			all_settled &= site.resolved || site.failed;

		// Only search while the user wants the bars gone; there is nothing to
		// undo for sites that were never found.
		if (enabled && !all_settled && !g_gave_up && now - g_last_scan >= kScanIntervalMs)
		{
			if (g_first_scan == 0)
				g_first_scan = now;
			g_last_scan = now;
			scan();
			if (now - g_first_scan >= kGiveUpAfterMs)
				g_gave_up = true;
		}

		if (now - g_last_verify >= kVerifyIntervalMs)
		{
			g_last_verify = now;
			enforce(enabled);
		}

		report(enabled);
	}
}
