// Locks the game process to the 3D V-Cache CCD (ccd_pick.hpp), 1.5.9.
// Add-on only.
#pragma once

namespace rdr2max::cpu_affinity
{
	// At start-up, before the game creates most of its threads: reads the
	// cache topology and, with PinToX3DCcd on, sets the process affinity to
	// the X3D CCD. Reports through Feature::CpuLock. With the option off it
	// changes nothing (the affinity Windows gave the game stays).
	void apply_at_startup();
	// Worker: re-applies if something (the game, a tool) widened the
	// affinity again; cheap (one GetProcessAffinityMask), at most every 10 s.
	void tick();
}
