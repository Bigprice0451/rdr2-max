#pragma once
#include <string>

namespace rdr2max::live_quality
{
	// Worker thread, after composing the same document used for persistence.
	void submit(bool optimized, const std::string &xml);
	// Called on the existing Script Hook game thread. Idle cost is one atomic load.
	void script_tick();
}
