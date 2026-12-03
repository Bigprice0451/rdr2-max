// The settings the addon enforces until the user captures their own.
//
// Written to RDR2MaxSettings.ini next to the addon the first time it runs; that
// file is the source of truth from then on and can be edited, or replaced from
// the overlay with "Capture current in-game settings".
//
// Where the values come from (system.xml format version 37):
//  - Value ranges for sliders: Forceflow's rdr2_settings_parser
//    (waterSimulationQuality 0..4, lodScale 0.75..1, grassLod 0.5..3,
//    anisotropicFiltering index 0..4 = 16x, reflectionMSAA index 0..3 = 8x).
//  - kSettingLevel_Ultra is used only for settings the in-game menu offers
//    Ultra for; Fur Quality tops out at High.
//  - The owner's own rules (2026-12-01), which win over "max":
//    reflection MSAA at most 2x; TAA and every sharpening off (TAA
//    sharpening = sharpenIntensity, DLSS sharpening = dlssSharpen); in-game
//    V-Sync and triple buffering off (G-SYNC + V-Sync come from the NVIDIA
//    driver profile, see nvidia_drs.hpp); NVIDIA Reflex off. These are in
//    fixed_rules(), not the editable profile, so neither editing
//    RDR2MaxSettings.ini nor "Capture" can undo them.
//  - 1.4.1: 1.4.0 wrote taa Off and reflectionMSAA 1 for the first time and
//    the owner saw water glitching and a white screen on the next launch.
//    taa Off under DLSS is a state the game's menu never produces (it greys
//    TAA out once DLSS is on), and reflection MSAA is applied to the water
//    reflections, so both are now opt-in (ForceTaaOff, ReflectionMSAA2x in
//    ReShade.ini) and the defaults are what the game had before the addon:
//    taa High (DLSS replaces it as the anti-aliasing) and reflection MSAA off.
//  - Resolution, frame rate, motion blur and resolution scale are left
//    alone: those are preferences, not "quality".
//  - HDR (owner's request, 1.5.0, hdr_mode.hpp): `hdr` is always set, false
//    while RenoDX makes the HDR (Psycho V, the default), true for the game's
//    own HDR.
//  - Exclusive fullscreen (owner's request, 1.4.2): `windowed` 0 = fullscreen,
//    1 = windowed, 2 = borderless. On by default (ForceExclusiveFullscreen);
//    when off, the add-on leaves the screen type alone.
//  - DLSS is always on (fixed_rules): it is the anti-aliasing. DLAA vs DLSS Quality is decided in the NGX hook.
#pragma once

#include <string>

namespace rdr2max
{
	inline constexpr const char *kDefaultProfileHeader =
		"; RDR2 Max Settings profile, enforced into Documents\\Rockstar Games\\Red Dead Redemption 2\\Settings\\system.xml\r\n"
		"; One 'name = value' per line, names exactly as in system.xml. Lines starting with ; are comments.\r\n"
		"; Easiest way to change it: set the game's menu the way you want, then press\r\n"
		"; 'Capture current in-game settings' in the ReShade overlay (RDR2 Max tab).\r\n"
		"; Delete this file to get the built-in defaults back.\r\n";

	inline constexpr const char *kDefaultProfileBody =
		"; --- graphics ---\r\n"
		"textureQuality = kSettingLevel_Ultra\r\n"
		"anisotropicFiltering = 4\r\n"
		"lightingQuality = kSettingLevel_Ultra\r\n"
		"ambientLightingQuality = kSettingLevel_Ultra\r\n"
		"shadowQuality = kSettingLevel_Ultra\r\n"
		"farShadowQuality = kSettingLevel_Ultra\r\n"
		"ssao = kSettingLevel_Ultra\r\n"
		"reflectionQuality = kSettingLevel_Ultra\r\n"
		"mirrorQuality = kSettingLevel_Ultra\r\n"
		"waterQuality = kSettingLevel_Ultra\r\n"
		"volumetricsQuality = kSettingLevel_Ultra\r\n"
		"particleQuality = kSettingLevel_Ultra\r\n"
		"tessellation = kSettingLevel_Ultra\r\n"
		"; --- advanced graphics ---\r\n"
		"locked = false\r\n"
		"scatteringVolumeQuality = kSettingLevel_Ultra\r\n"
		"volumetricsRaymarchQuality = kSettingLevel_Ultra\r\n"
		"volumetricsLightingQuality = kSettingLevel_Ultra\r\n"
		"volumetricsRaymarchResolutionUnclamped = true\r\n"
		"particleLightingQuality = kSettingLevel_Ultra\r\n"
		"shadowSoftShadows = kSettingLevel_Ultra\r\n"
		"shadowGrassShadows = kSettingLevel_Ultra\r\n"
		"shadowLongShadows = true\r\n"
		"shadowParticleShadows = true\r\n"
		"terrainShadowQuality = kSettingLevel_Ultra\r\n"
		"worldHeightShadowQuality = 1.000000\r\n"
		"directionalScreenSpaceShadowQuality = 1.000000\r\n"
		"ambientMaskVolumesHighPrecision = true\r\n"
		"ssaoFullScreenEnabled = true\r\n"
		"waterReflectionQuality = kSettingLevel_High\r\n"
		"waterLightingQuality = kSettingLevel_Ultra\r\n"
		"waterSimulationQuality = 4\r\n"
		"waterReflectionSSR = true\r\n"
		"lodScale = 1.000000\r\n"
		"grassLod = 3.000000\r\n"
		"treeQuality = kSettingLevel_Ultra\r\n"
		"treeTessellationEnabled = true\r\n"
		"POMQuality = kSettingLevel_Ultra\r\n"
		"decalQuality = kSettingLevel_Ultra\r\n"
		"furDisplayQuality = kSettingLevel_High\r\n"
		"deepsurfaceQuality = kSettingLevel_Ultra\r\n";

	// The "Optimized" graphics preset (1.5.18, owner's request): laid over the
	// editable profile above, so every setting it does not name keeps the
	// profile's value. Chosen in the overlay (GraphicsPreset=optimized).
	//
	// Source: the r/PCRedDead post "RDR2 overall recommended graphical settings"
	// (yn4jhz; values the owner believes come from Digital Foundry), which the
	// owner pasted on 2026-12-03, with the owner's rules on top:
	//  - "lean higher": where the post settles for Medium, use High (RTX 4090).
	//    Where it names a higher value (Ultra/High/Off) that value is used.
	//  - No base MSAA, no sharpening, its DLSS advice ignored: those stay in
	//    fixed_rules(), which wins over this list.
	//  - Reflection MSAA 2x: forced by the enforcer through
	//    FixedRuleChoices::reflection_msaa_2x while this preset is chosen.
	// Post value -> value used, where they differ:
	//    Lighting Medium -> High, Reflection Medium -> High, Water Medium -> High,
	//    Near Volumetric Resolution Medium -> High, Water Reflection Medium -> High,
	//    Water Refraction Medium -> High (already a fixed rule), Fur Medium -> High.
	// Sliders: Water Physics "3/4" -> waterSimulationQuality 3 (stored 0..4);
	// Geometry LOD "3" of 5 -> lodScale 0.75 + 3 * 0.05 = 0.9 (stored 0.75..1);
	// Grass LOD "6" of 10 -> grassLod 0.5 + 6 * 0.25 = 2.0 (stored 0.5..3,
	// 10 = 3.0, the max profile's value).
	inline constexpr const char *kOptimizedProfileBody =
		"lightingQuality = kSettingLevel_High\r\n"            // post: Medium (up to 30% FPS)
		"ambientLightingQuality = kSettingLevel_Ultra\r\n"    // Global Illumination
		"shadowQuality = kSettingLevel_High\r\n"
		"farShadowQuality = kSettingLevel_Ultra\r\n"
		"ssao = kSettingLevel_Ultra\r\n"
		"reflectionQuality = kSettingLevel_High\r\n"          // post: Medium (up to 20%)
		"mirrorQuality = kSettingLevel_Ultra\r\n"
		"waterQuality = kSettingLevel_High\r\n"               // post: Medium (up to 15%)
		"volumetricsQuality = kSettingLevel_High\r\n"         // post: High or Medium
		"particleQuality = kSettingLevel_Ultra\r\n"
		"tessellation = kSettingLevel_Ultra\r\n"
		"scatteringVolumeQuality = kSettingLevel_High\r\n"    // Near Volumetric Resolution, post: Medium
		"volumetricsRaymarchQuality = kSettingLevel_Ultra\r\n" // Far Volumetric Resolution
		"volumetricsLightingQuality = kSettingLevel_High\r\n" // Volumetric Lighting
		"volumetricsRaymarchResolutionUnclamped = false\r\n"
		"particleLightingQuality = kSettingLevel_Ultra\r\n"
		"shadowSoftShadows = kSettingLevel_Ultra\r\n"
		"shadowGrassShadows = kSettingLevel_High\r\n"
		"shadowLongShadows = true\r\n"
		"ssaoFullScreenEnabled = false\r\n"                   // Full Resolution AO off
		"waterReflectionQuality = kSettingLevel_High\r\n"     // post: Medium
		"waterSimulationQuality = 3\r\n"                      // Water Physics 3/4 ("never 4/4")
		"lodScale = 0.900000\r\n"                             // Geometry LOD 3 of 5
		"grassLod = 2.000000\r\n"                             // Grass LOD 6 of 10
		"treeQuality = kSettingLevel_Ultra\r\n"
		"POMQuality = kSettingLevel_High\r\n"
		"decalQuality = kSettingLevel_Ultra\r\n"
		"furDisplayQuality = kSettingLevel_High\r\n";         // post: Medium
	// Tree Tessellation: the post says Off; the owner keeps it ON (2026-12-03),
	// so it is not listed and the Max profile's "true" stays.

	// The owner's fixed rules, written whenever "Keep every setting at max" is
	// on and winning over the same names in the editable profile
	// (settings_xml::merge_fixed): DLSS on, "Quality" in system.xml terms
	// (dlssIndex 2 / dlssQuality 2), no DLSS sharpening; the render resolution
	// it asks for is replaced by native while DLAA is chosen. TAA sharpening,
	// base MSAA and FXAA off, in-game V-Sync and triple buffering off, Reflex
	// off. TAA, reflection MSAA and the screen type are added by fixed_rules().
	inline constexpr const char *kDlssOnEntries =
		// Ultra refraction caused neon water and full-frame white flashes at the Saint Denis docks
		// with Vulkan and DLAA. Keep the other water settings independent.
		"waterRefractionQuality = kSettingLevel_High\r\n"
		"dlssIndex = 2\r\n"
		"dlssQuality = 2\r\n"
		"dlssSharpen = 0.000000\r\n"
		"fsr2Index = 0\r\n" // FSR 2 and DLSS are mutually exclusive
		"vSync = 0\r\n"
		"tripleBuffered = false\r\n"
		"ReflexSettings = kSettingReflex_Off\r\n"
		"sharpenIntensity = 0.000000\r\n"
		"msaa = 0\r\n"            // base MSAA off: DLSS/DLAA is the anti-aliasing
		"fxaaEnabled = false\r\n";

	struct FixedRuleChoices
	{
		bool taa_off = false;              // ForceTaaOff
		bool reflection_msaa_2x = false;   // ReflectionMSAA2x
		bool exclusive_fullscreen = true;  // ForceExclusiveFullscreen
		bool renodx_hdr = true;            // PsychoV: RenoDX makes the HDR, so the game's is off
	};

	// kDlssOnEntries plus the choices: TAA High unless `taa_off`, reflection
	// MSAA off (index 0) unless `reflection_msaa_2x` (index 1 = 2x) (both
	// opt-in since 1.4.1, see the note at the top), and `windowed = 0`
	// (exclusive fullscreen) when `exclusive_fullscreen`, and the game's HDR
	// off under RenoDX, on otherwise.
	inline std::string fixed_rules(const FixedRuleChoices &choices)
	{
		return std::string(kDlssOnEntries) +
			(choices.taa_off ? "taa = kSettingLevel_Off\r\n" : "taa = kSettingLevel_High\r\n") +
			(choices.reflection_msaa_2x ? "reflectionMSAA = 1\r\n" : "reflectionMSAA = 0\r\n") +
			(choices.exclusive_fullscreen ? "windowed = 0\r\n" : "") +
			(choices.renodx_hdr ? "hdr = false\r\n" : "hdr = true\r\n");
	}
}
