#pragma once

#include "quality_fields.hpp"

namespace rdr2max::quality
{
	// Script Hook game fiber only. Yields across the game's renderer transaction.
	bool apply_game(const Values &target, std::string &detail);

	// Owns no work between requests. If a game transaction outlives the UI
	// timeout or a script fiber restart, finish its readback on the next tick.
	bool finishing_game_apply();
	bool finish_game_apply(std::string &detail, bool &applied);
}
