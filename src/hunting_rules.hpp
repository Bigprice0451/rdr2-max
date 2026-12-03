// Perfect hunting: the decisions, kept free of Windows and the game so they
// can be unit tested (tests/test_main.cpp: test_hunting_rules).
//
// How RDR2 grades a kill (native docs: alloc8or's RDR3 native DB):
//  - Every animal has a "ped quality" (_GET_PED_QUALITY): PQ_LOW (1 star),
//    PQ_MEDIUM (2 stars), PQ_HIGH (3 stars). It is what binoculars/Study show.
//  - Every hit lowers its "damage cleanliness" (_GET_PED_DAMAGE_CLEANLINESS):
//    POOR, GOOD, PERFECT. A wrong weapon or a bad shot is what drops it.
//  - When you skin or loot it, the game computes the pelt and the loot
//    (meat, feathers, antlers, ...) from those two values
//    (_COMPUTE_SATCHEL_ITEM_FOR_PED_CARCASS / _COMPUTE_LOOT_FOR_PED_CARCASS
//    take damageCleanliness and a skinning quality derived from ped quality).
// So an animal that is 3-star and PERFECT clean at the moment it is skinned
// gives the perfect pelt and the full perfect loot, whatever weapon was used.
#pragma once

namespace rdr2max::hunting
{
	// ePedQuality
	inline constexpr int kQualityInvalid = -1;
	inline constexpr int kQualityHigh = 2; // 3 stars
	// ePedDamageCleanliness
	inline constexpr int kCleanlinessPerfect = 2;
	// eAnimalRarityLevel
	inline constexpr int kRarityLegendary = 2;

	// What the script read about one ped, in the order it reads it.
	struct Animal
	{
		bool is_animal = false;   // GET_IS_ANIMAL
		bool is_human = false;    // IS_PED_HUMAN
		bool is_player = false;   // IS_PED_A_PLAYER
		bool has_owner = false;   // _GET_ACTIVE_ANIMAL_OWNER != 0 (player's horse, camp dog, ...)
		bool is_player_mount = false; // GET_MOUNT / _GET_LAST_MOUNT of the player
		int rarity = 0;           // _GET_ANIMAL_RARITY
		bool skinned = false;     // _IS_ANIMAL_SKINNED
		int quality = kQualityInvalid; // _GET_PED_QUALITY
		int cleanliness = kCleanlinessPerfect; // _GET_PED_DAMAGE_CLEANLINESS
		bool damaged = false;     // _GET_PED_DAMAGED
	};

	// Wild game the toggle applies to. Left alone: people, the player,
	// owned animals (your horses and dogs, camp animals), legendary animals
	// (their pelts are fixed and missions depend on them), animals already
	// skinned, and peds without a quality (the game doesn't grade them).
	bool is_game(const Animal &animal);

	struct Fix
	{
		bool set_quality = false;     // _SET_PED_QUALITY(ped, kQualityHigh)
		bool set_cleanliness = false; // _SET_PED_DAMAGE_CLEANLINESS(ped, kCleanlinessPerfect)
		bool clear_damaged = false;   // _SET_PED_DAMAGED(ped, false)
		bool any() const { return set_quality || set_cleanliness || clear_damaged; }
	};

	// Only what differs is written, so an animal that is already perfect
	// costs reads only.
	Fix fix_for(const Animal &animal);
}
