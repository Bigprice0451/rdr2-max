// HDR mode (owner's request, 1.5.0): "Psycho V" or the game's own HDR.
//
// Psycho V is the default tonemapper of the RenoDX HDR mod for RDR2
// (renodx-rdr2vk.addon64, a ReShade add-on by mqhaji, see
// github.com/clshortfuse/renodx/discussions/630). RenoDX makes its own HDR10
// output from the game's SDR rendering, so it needs:
//   - Vulkan (it has no DX12 support),
//   - the game's own HDR off (system.xml `hdr = false`),
//   - Windows HDR on.
// With the switch on (the default) the add-on keeps all of that in place and
// holds RenoDX's tonemapper on Psycho V; switched off, it disables RenoDX
// through ReShade's own [ADDON] DisabledAddons list (the file stays, so the
// purge guard doesn't fight it) and turns the game's HDR on. Both apply from
// the next launch, because RenoDX and the game read them at startup.
//
// The ReShade.ini changes are computed here (portable, unit-tested);
// addon_main.cpp reads and writes them through ReShade's config API, and the
// system.xml values go through default_profile.hpp's fixed rules.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace rdr2max::hdr_mode
{
	inline constexpr wchar_t kRenoDxFile[] = L"renodx-rdr2vk.addon64";
	inline constexpr char kRenoDxAddonName[] = "RenoDX"; // its NAME export, what DisabledAddons matches
	// RenoDX always starts on preset 1 and reads it from this section.
	inline constexpr char kRenoDxPresetSection[] = "renodx-preset1";
	inline constexpr char kToneMapKey[] = "ToneMapType";
	inline constexpr int kToneMapPsychoV = 2; // labels: Vanilla, RenoDX (Vanilla+), RenoDX (PsychoV)
	// UI brightness (1.5.5, owner's request): RenoDX's own "UI Brightness"
	// setting (HUD, menus and subtitles, in nits), the same key its tab saves.
	// RenoDX reads its settings once, when it loads at game start, and writes
	// all of them back whenever one of its own sliders changes. RDR2 Max keeps
	// no copy of its own: the running value lives in RenoDX's shader data
	// (found below, 1.5.6, so the slider is live) and the saved value in this
	// key. Default and range copied from RenoDX's src/games/rdr2vk/addon.cpp.
	inline constexpr char kUiNitsKey[] = "ToneMapUINits";
	inline constexpr char kGameNitsKey[] = "ToneMapGameNits"; // same default/range
	// Peak brightness (1.5.7): RenoDX's "Peak Brightness", 48-10000 nits,
	// default 1000. RDR2 Max sets it to the screen's own peak (display_hdr.hpp)
	// while "Match peak brightness to my screen" is on.
	inline constexpr char kPeakNitsKey[] = "ToneMapPeakNits";
	inline constexpr float kPeakNitsDefault = 1000.0f;
	inline constexpr float kPeakNitsMax = 10000.0f;
	float peak_nits_in_effect(bool stored, float value);
	// The peak to use for a screen reporting `max_nits`, or nullopt when the
	// report is not a usable HDR peak (0 from a screen without HDR data, or
	// nonsense): such a report never changes RenoDX's value.
	std::optional<float> peak_for_screen(float max_nits);
	inline constexpr float kUiNitsDefault = 203.0f;
	inline constexpr float kUiNitsMin = 48.0f;
	inline constexpr float kUiNitsMax = 500.0f;
	// What RenoDX will use for a stored value (it clamps the same way); a
	// missing key means its default.
	float ui_nits_in_effect(bool stored, float value);

	// RenoDX's running shader data (1.5.6). RenoDX has no API for other
	// add-ons; its settings are copied into one global struct,
	// `ShaderInjectData shader_injection` (src/games/rdr2vk/shared.h: 21
	// floats, ReShade.log confirms "with slot count 21"), which it pushes to
	// the GPU as push constants at every pipeline bind. Writing
	// graphics_white_nits there changes the HUD brightness on the next frame,
	// exactly as RenoDX's own slider does. The struct is found by value in
	// RenoDX's writable sections, and only an unambiguous match is used; any
	// other result (a RenoDX update that changed the layout) falls back to
	// "applies from the next launch".
	inline constexpr size_t kInjectionFloats = 21;
	inline constexpr size_t kInjectionToneMapType = 0;
	inline constexpr size_t kInjectionPeakNits = 1;
	inline constexpr size_t kInjectionGameNits = 2;
	inline constexpr size_t kInjectionUiNits = 3;
	inline constexpr size_t kInjectionIsTonemapped = 20;
	struct InjectionExpect
	{
		float tone_map_type;   // ToneMapType as RenoDX loaded it
		float game_nits;       // ToneMapGameNits, ui_nits_in_effect-style default
		float ui_nits;         // ToneMapUINits
	};
	// Indexes (in floats) where `words` holds a struct that fits.
	std::vector<size_t> find_injection(const float *words, size_t count, const InjectionExpect &expect);
	// Re-check of a found struct before each write.
	bool injection_plausible(const float *data);

	// ReShade built-ins the RenoDX author recommends disabling with it.
	inline constexpr const char *kRecommendedOff[] = { "Generic Depth", "Effect Runtime Sync" };

	// ReShade returns and takes lists as '\0'-separated strings.
	std::vector<std::string> split_list(const std::string &joined);
	std::string join_list(const std::vector<std::string> &items);

	// The DisabledAddons list for the mode: RenoDX (with or without an
	// "@file" suffix) removed and the recommended built-ins added for Psycho V,
	// RenoDX added for the game's own HDR. Everything else is kept in order.
	// `changes` gets one readable line per change (empty = already right).
	std::vector<std::string> disabled_addons(const std::vector<std::string> &current, bool psycho_v, std::vector<std::string> &changes);
}
