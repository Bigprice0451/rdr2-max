// "Smooth cloth physics (60 Hz)" option, Windows side (1.5.14).
//
// RDR2 limits every piece of simulated cloth (laundry, flags, tents, sacks,
// rifle straps and similar) to one physics step per 25 ms, and
// because it resets that timer instead of carrying the remainder, cloth ends
// up stepping only 30 to 40 times a second. The option
// patches that one reset so cloth steps exactly 60 times a second, in real
// time. cloth_patch.hpp explains the game code, the patch and why it cannot
// make cloth move faster than real time.
//
// Lifecycle (all on the worker thread except set_enabled_live):
//   1. While the option is on and the patch is not installed, scan the game's
//      code every 2 s for the signature (the code is decrypted during start).
//   2. Found: allocate the cave near the game, write it, then swap the reset
//      for a jump with one atomic compare-exchange. Installed once per run and
//      never removed (the cave's off path is the game's own instruction).
//   3. From then on the option only flips the cave's on/off byte, so turning
//      it on or off takes effect on the next frame, no restart.
//   4. Every second, check the jump is still there; if the game puts its
//      original bytes back, install again; if something else changed them,
//      switch the cave off and leave the code alone.
// If the option is off from the start, nothing is scanned or written.
#pragma once

namespace rdr2max::cloth_rate
{
	void tick();

	// Called by the overlay when the checkbox changes, so an installed patch
	// switches at once instead of at the next worker tick.
	void set_enabled_live(bool enabled);
}
