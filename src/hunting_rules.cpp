#include "hunting_rules.hpp"

namespace rdr2max::hunting
{
	bool is_game(const Animal &animal)
	{
		return animal.is_animal && !animal.is_human && !animal.is_player && !animal.has_owner && !animal.is_player_mount &&
			animal.rarity != kRarityLegendary && !animal.skinned && animal.quality != kQualityInvalid;
	}

	Fix fix_for(const Animal &animal)
	{
		Fix fix;
		if (!is_game(animal))
			return fix;
		fix.set_quality = animal.quality != kQualityHigh;
		fix.set_cleanliness = animal.cleanliness != kCleanlinessPerfect;
		fix.clear_damaged = animal.damaged;
		return fix;
	}
}
