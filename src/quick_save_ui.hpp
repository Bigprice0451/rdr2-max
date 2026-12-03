// The "Quick Saves" tab of the "RDR2 Max" overlay window (quick_save.hpp does the work).
//
// Laid out like the owner's Death Stranding mod: the Quick Save keys, Auto
// Save and its countdown, then the Quick and Auto lists with thumbnails, a
// Load button per save, and Keep last per list. Every destructive step asks
// first. Render thread only.
#pragma once

namespace reshade::api { struct effect_runtime; }

namespace rdr2max::quick_save_ui
{
	// `save_config` writes the options back to ReShade.ini.
	void draw(reshade::api::effect_runtime *runtime, void (*save_config)());

	// Frees the thumbnail textures; call from destroy_effect_runtime, while
	// the device still exists.
	void release_textures();

	// The save toast: a small notice at the top of the screen when a Quick
	// Save or Auto Save starts, is saved, or is not made, like the Death
	// Stranding mod's. Drawn every frame from ReShade's reshade_overlay
	// event, so it shows while playing with the overlay closed.
	void draw_toast(reshade::api::effect_runtime *runtime);

	// True while the tab is waiting for a key to assign (Quick Save keys
	// must not fire then).
	bool assigning_key();
}
