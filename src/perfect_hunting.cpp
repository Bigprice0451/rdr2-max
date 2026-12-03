#include "perfect_hunting.hpp"
#include "hunting_rules.hpp"
#include "options.hpp"
#include "script_hook.hpp"
#include "status.hpp"

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <string>

namespace rdr2max::perfect_hunting
{
	namespace
	{
		// Native hashes and signatures from alloc8or's RDR3 native DB
		// (https://alloc8or.re/rdr3/nativedb/). Hashes are stable across updates.
		namespace native
		{
			constexpr uint64_t PLAYER_ID = 0x217E9DC48139933D;                // Player ()
			constexpr uint64_t PLAYER_PED_ID = 0x096275889B8E0EE0;            // Ped ()
			constexpr uint64_t NETWORK_IS_GAME_IN_PROGRESS = 0x10FAB35428CCC9D7; // BOOL ()
			constexpr uint64_t GET_IS_LOADING_SCREEN_ACTIVE = 0x71D4BF5890659B0C; // BOOL ()
			constexpr uint64_t DOES_ENTITY_EXIST = 0xD42BD6EB2E0F1677;        // BOOL (Entity)
			constexpr uint64_t GET_IS_ANIMAL = 0x9A100F1CF4546629;            // BOOL (Entity)
			constexpr uint64_t IS_PED_HUMAN = 0xB980061DA992779D;             // BOOL (Ped)
			constexpr uint64_t IS_PED_A_PLAYER = 0x12534C348C6CB68B;          // BOOL (Ped)
			constexpr uint64_t GET_ACTIVE_ANIMAL_OWNER = 0xF103823FFE72BB49;  // Ped (Ped animal)
			constexpr uint64_t GET_MOUNT = 0xE7E11B8DCBED1058;                // Ped (Ped)
			constexpr uint64_t GET_LAST_MOUNT = 0x4C8B59171957BCF7;           // Ped (Ped)
			constexpr uint64_t GET_SADDLE_HORSE_FOR_PLAYER = 0xB48050D326E9A2F3; // Ped (Player)
			constexpr uint64_t GET_ANIMAL_RARITY = 0xF8B48A361DC388AE;        // int (Ped)
			constexpr uint64_t IS_ANIMAL_SKINNED = 0x88A5564B19C15391;        // BOOL (Ped)
			constexpr uint64_t GET_PED_QUALITY = 0x7BCC6087D130312A;          // int (Ped)
			constexpr uint64_t SET_PED_QUALITY = 0xCE6B874286D640BB;          // void (Ped, int)
			constexpr uint64_t GET_PED_DAMAGE_CLEANLINESS = 0x88EFFED5FE8B0B4A; // int (Ped)
			constexpr uint64_t SET_PED_DAMAGE_CLEANLINESS = 0x7528720101A807A5; // void (Ped, int)
			constexpr uint64_t GET_PED_DAMAGED = 0x6CFC373008A1EDAF;          // BOOL (Ped)
			constexpr uint64_t SET_PED_DAMAGED = 0xDACE03C65C6666DB;          // void (Ped, BOOL)
		}

		// Four passes a second: a fresh kill is clean again long before the
		// player can walk up to it. One pass is a few native calls per loaded
		// ped on the script thread (no per-frame work, no render-thread work).
		constexpr DWORD kIntervalMs = 250;
		// Script Hook's own examples use 1024; the game keeps far fewer loaded.
		constexpr int kMaxPeds = 1024;

		std::atomic<bool> g_running { false };
		std::atomic<bool> g_online { false };
		std::atomic<uint32_t> g_upgraded { 0 }; // animals changed this session

		using script_hook::call;

		hunting::Animal read_animal(int ped, int player_ped, const int (&player_mounts)[3])
		{
			hunting::Animal a;
			// Cheapest rejections first: most loaded peds are people.
			a.is_animal = call<int>(native::GET_IS_ANIMAL, ped) != 0;
			if (!a.is_animal)
				return a;
			a.is_human = call<int>(native::IS_PED_HUMAN, ped) != 0;
			a.is_player = ped == player_ped || call<int>(native::IS_PED_A_PLAYER, ped) != 0;
			for (int mount : player_mounts)
				a.is_player_mount = a.is_player_mount || (mount != 0 && mount == ped);
			a.has_owner = call<int>(native::GET_ACTIVE_ANIMAL_OWNER, ped) != 0;
			if (a.is_human || a.is_player || a.is_player_mount || a.has_owner)
				return a;
			a.rarity = call<int>(native::GET_ANIMAL_RARITY, ped);
			a.skinned = call<int>(native::IS_ANIMAL_SKINNED, ped) != 0;
			a.quality = call<int>(native::GET_PED_QUALITY, ped);
			a.cleanliness = call<int>(native::GET_PED_DAMAGE_CLEANLINESS, ped);
			a.damaged = call<int>(native::GET_PED_DAMAGED, ped) != 0;
			return a;
		}

		void pass(int (&peds)[kMaxPeds])
		{
			const int player = call<int>(native::PLAYER_ID);
			const int player_ped = call<int>(native::PLAYER_PED_ID);
			const int player_mounts[3] = {
				call<int>(native::GET_MOUNT, player_ped),
				call<int>(native::GET_LAST_MOUNT, player_ped),
				call<int>(native::GET_SADDLE_HORSE_FOR_PLAYER, player),
			};
			const int count = script_hook::get_all_peds(peds, kMaxPeds);
			for (int i = 0; i < count; ++i)
			{
				const int ped = peds[i];
				if (ped == 0 || !call<int>(native::DOES_ENTITY_EXIST, ped))
					continue;
				const hunting::Animal animal = read_animal(ped, player_ped, player_mounts);
				const hunting::Fix fix = hunting::fix_for(animal);
				if (fix.set_quality)
					call(native::SET_PED_QUALITY, ped, hunting::kQualityHigh);
				if (fix.set_cleanliness)
					call(native::SET_PED_DAMAGE_CLEANLINESS, ped, hunting::kCleanlinessPerfect);
				if (fix.clear_damaged)
					call(native::SET_PED_DAMAGED, ped, 0);
				// Counted once per animal: a fresh one is upgraded on quality;
				// later passes only re-clean it after hits.
				if (fix.set_quality)
					++g_upgraded;
			}
		}

		void script_main()
		{
			static int peds[kMaxPeds]; // script fibers have small stacks
			g_running = true;
			for (;;)
			{
				if (options().perfect_hunting.load())
				{
					const bool online = call<int>(native::NETWORK_IS_GAME_IN_PROGRESS) != 0;
					g_online = online;
					if (!online && !call<int>(native::GET_IS_LOADING_SCREEN_ACTIVE))
						pass(peds);
				}
				script_hook::wait(kIntervalMs);
			}
		}
	}

	void start()
	{
		script_hook::add_script(&script_main);
	}

	void worker_tick()
	{
		if (!options().perfect_hunting.load())
		{
			set_status(Feature::Hunting, State::Off, "off (PerfectHunting=0)");
			return;
		}
		switch (script_hook::state())
		{
		case script_hook::State::NotLoaded:
			set_status(Feature::Hunting, State::Warning, "waiting for Script Hook RDR2 (needs ScriptHookRDR2.dll, dinput8.dll and RDR2MaxScriptHook.asi in the game folder)");
			return;
		case script_hook::State::Failed:
			set_status(Feature::Hunting, State::Error, script_hook::state_text());
			return;
		default:
			break;
		}
		if (!script_hook::script_registered(&script_main))
		{
			set_status(Feature::Hunting, State::Error, "Script Hook RDR2 did not accept the hunting script (unsupported version?)");
			return;
		}
		if (!g_running.load())
		{
			set_status(Feature::Hunting, State::Working, "starting (runs once story mode has loaded)");
			return;
		}
		if (g_online.load())
		{
			set_status(Feature::Hunting, State::Off, "paused in Red Dead Online (story mode only)");
			return;
		}
		// Status changes are logged, so report the count in steps instead of
		// writing a log line for every animal.
		const uint32_t upgraded = g_upgraded.load();
		const uint32_t shown = upgraded < 10 ? upgraded : upgraded < 100 ? upgraded / 10 * 10 : upgraded / 100 * 100;
		set_status(Feature::Hunting, State::Ok,
			"on: every wild animal is 3 stars with a perfect pelt and perfect parts (" +
			std::string(upgraded >= 10 ? "at least " : "") + std::to_string(shown) + " animals upgraded this session)");
	}
}
