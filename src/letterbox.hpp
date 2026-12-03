// Cutscene / cinematic-camera black bars.
//
// RDR2 renders the full frame and paints the bars on top; whether they are
// drawn is decided by the immediate byte of a `mov byte ptr [rip+x], imm8`
// store. Setting that immediate to 0 stops the bars. The instructions are
// found by byte signature every launch (no fixed offsets), and the original
// byte is checked before anything is written, so a game update that changes
// the code makes the feature report "not found" instead of writing blindly.
//
// Signatures (both MIT licensed, verified by their authors on 1.0.1491.50):
//  - "letterbox enable": RDR2FullFrame by hungr1yuri,
//    C6 05 ?? ?? ?? ?? 01 77 07 40 88 3D, immediate 01 -> 00.
//  - "letterbox alpha": rdr2-ultrawide-proper-black-bar-fix by rschi (also
//    used by RDR2NoBlackBars.asi), C6 05 ?? ?? ?? ?? FF 0F 28 74 24 60,
//    immediate FF -> 00.
#pragma once

namespace rdr2max::letterbox
{
	// Called repeatedly from the worker thread. Scans (throttled) until the
	// patch sites are found, then keeps them in the state the options ask for:
	// patched while "remove black bars" is on (re-applied if the game restores
	// them), original bytes while it is off.
	void tick();
}
