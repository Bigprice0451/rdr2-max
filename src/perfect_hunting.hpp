// Perfect hunting (1.5.15): every wild animal is a 3-star animal, and every
// kill is a perfect, clean kill, so skinning or looting it always gives the
// perfect pelt and the full, perfect set of meat and other parts, whatever
// weapon or shot was used. Story mode only. Live toggle: Options::perfect_hunting.
//
// How it works: a Script Hook script (its own fiber on the game's script
// thread, registered next to the Quick Saves script, see script_hook.hpp)
// wakes every kIntervalMs, lists the peds the game has loaded and, for each
// one that is wild game (hunting_rules.hpp: is_game), sets its ped quality to
// 3 stars and its damage cleanliness to PERFECT whenever the game has
// lowered them. Doing it continuously (not only at death) means the stars
// already show as 3 when you study the animal, and a hit that dirtied the
// carcass is undone within a quarter of a second, long before you can reach
// it to skin it. Only game natives looked up by hash are used, so it holds
// across game updates for as long as Script Hook supports the game build.
//
// Not changed: animals you already skinned or stowed before turning it on,
// legendary animals, your own horses and dogs, and people. Turning it off
// stops the script touching animals; animals already upgraded stay upgraded.
//
// Diagnose: the overlay's "Perfect hunting" line and RDR2MaxStatus.txt show
// whether the script is running and how many animals it has upgraded.
#pragma once

namespace rdr2max::perfect_hunting
{
	// Before quick_save::start(): queues the script with script_hook.
	void start();
	// Worker thread: keeps the status line current.
	void worker_tick();
}
