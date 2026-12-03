# Handoff: white flashing and flashing water with DLSS (RDR2 Max)

## December 1 swamp follow-up

The owner still saw muted color cycling after the dock fix. The dock frame counter was tuned for neon and near-white frames. At Maclean’s House, a separate pass showed solid red water. After changing only Water Reflection Quality from Ultra to High in the startup profile and XML, the owner reported the focused swamp scene looked stable. The latest defaults use High for both water reflection and refraction. Compare a patch of water across frames and confirm the scene by eye. The original neon threshold alone cannot certify normal water color.

## Water refraction test on the owner's PC

Use the nighttime Story save at the Saint Denis docks. Face the moored boats and the freight warehouse. Restart RDR2 between changes. The game reads `system.xml` before the add-on starts enforcing its profile.

At 3440Ã—1440 on Vulkan with the RTX 4090, DLSS 310.9.1.0, ForceDLAA and preset K, the original Ultra refraction run produced 2,205 frames with large patches of neon colour and 32 mostly white frames in a 40-second gameplay sample (2,498 frames total). Disabling only water screen-space reflections still produced both faults. With reflections restored and only refraction reduced to High, the same dock produced zero of either in 4,306 captured frames over 73 seconds.

A normal Steam relaunch with Ultra restored reproduced both faults again. In a 14-second sample, 826 of 839 frames had neon water and six were mostly white. The next normal Steam launch loaded the installed 1.4.3 add-on with High refraction. From 2.00 to 119.98 seconds of that capture, all 7,096 measured gameplay frames passed both checks. The status report recorded DLSS DLL 310.9.1.0, ForceDLAA, preset K and Vulkan. Build verification passed 213 unit checks including the PE fixture, and the exported add-on entry points and NGX ABI slots were verified.

The still image `RDR2Max-project/verification/water-refraction-comparison.jpg` in the game directory shows Ultra above High at the same dock. This comparison isolates the triggering setting on this installation. It does not identify a specific defect inside NVIDIA's DLL or Rockstar's shaders.

The installed profile is `RDR2MaxSettings.ini` beside the game executable. With 1.4.4 and `KeepMaxSettings=1`, the fixed rule enforces High even when this profile requests Ultra or omits refraction. On 1.4.3, set `waterRefractionQuality = kSettingLevel_High` in the profile. Build 1.4.3 also uses High when it generates a new profile. The XML element is `<waterRefractionQuality>kSettingLevel_High</waterRefractionQuality>` under `advancedGraphics`. Water Reflection Quality, Water Lighting Quality, Water Physics, HDR, the NVIDIA driver profile and DLSS can all retain their previous settings.

For visual verification, inspect both the water and the whole frame. The comparison above used 860Ã—360 window captures. We measured each frame at 172Ã—72, excluding the top and bottom two rows. A neon frame had more than 5% of pixels with a brightest channel of at least 225 and a channel spread of at least 150 on an 8-bit scale. A white flash had more than half of pixels above 215 in every channel. Review the images as well, since loading slides and naturally bright scenes can cross these thresholds.

The following handoff describes the older 1.4.2 investigation.

Written 2026-12-01 04:35 UTC (2026-11-30 23:35 Toronto, the owner's time zone) for the next agent who picks up the open DLSS bug. Read `HANDOFF.md` first for the overall project: layout, build, deploy, and the PC paths in section 3.

**The owner's constraint, in their own words: "we are not turning off dlss".** DLSS, DLAA, preset K and the DLSS Swapper DLL are features the owner asked for. The job is to make them work without the flashing. Turning DLSS off is acceptable as a single diagnostic launch, but never as the fix or as the default.

Ground rules carried over from the owner:
- Story mode only.
- Never enter passwords.
- Don't launch the game; the owner tests it. Read the results yourself from the files listed in section 4.
- Keep the PC copy (`RDR2Max-project`) and `HANDOFF.md` in sync after every change.
- Work must be complete, clean and tested. No hacks.

---

## 1. Symptom

The owner reports two things:
- **"the water is glitching like crazy"** and a **"white screen"**: crazy white flashing over the image.
- The water surface flashes and flickers.

Both are seen in normal story gameplay.

The setup:
- Vulkan, 3440x1440, RTX 4090, driver 621.40.
- HDR on in the game (`hdr = true`).
- G-SYNC and V-Sync from the driver, RTSS capping at 120 FPS.
- DLAA through the add-on, preset K, DLSS DLL 310.9.1.0.

No screenshot or video has been captured. Asking the owner for a short phone video of the flash would help tell the possibilities apart: whole-screen white frames, white speckles on bright highlights, or a shimmer on the water surface only.

## 2. Timeline (local time = America/Toronto, 2026-11-30)

**Before the add-on.** The owner's own system.xml is saved as `system.xml.rdr2max-backup`. It had:
- DLSS off (`dlssIndex 0`, `dlssQuality 5`, `dlssSharpen 0.35`).
- `taa High`, `sharpenIntensity 1.0`, `reflectionMSAA 0`.
- `vSync 1`, `tripleBuffered true`, `windowed 2` (borderless).
- Water at High (`waterQuality`, `waterRefractionQuality` and `waterReflectionQuality` at High; `waterSimulationQuality 3`).

There was no complaint in this state.

| When | Build | What became active in that launch |
|---|---|---|
| Runs 1-2 (earlier on 2026-11-30 / 2026-12-01 UTC) | 1.0.0 / 1.1.0 | DLSS turned on for the first time (`dlssIndex 2`, `dlssQuality 2`), DLAA override, DLSS 310.9.1.0 from DLSS Swapper replacing the game's DLL, max profile (water Ultra, `waterSimulationQuality 4`, etc.). The owner did not report flashing, but it is unknown how much they played. |
| Run 3, 22:58-23:06 | 1.3.0 | Preset K forced (6/6 hints verified at 23:06, about 7 min after launch, so almost no gameplay with it). In the same run the helper set the NVIDIA profile (V-Sync force on, G-SYNC allowed, G-SYNC fullscreen+windowed) and the add-on wrote `taa Off`, `sharpenIntensity 0`, `reflectionMSAA 1`, `vSync 0`, `tripleBuffered false`, `dlssSharpen 0`. All of these only take effect at the next launch. |
| Runs 4-5, 23:10 and 23:13 | 1.4.0 | **First launches with all of the run-3 changes in effect:** the NVIDIA profile, `taa Off`, `reflectionMSAA 1`, `sharpenIntensity 0`, `dlssSharpen 0`, `vSync 0`, `tripleBuffered false`, plus preset K in real gameplay and the stock ReShade effects hidden. **The owner reports water glitching and a white screen.** |
| 23:22 | 1.4.1 | Reverted `taa` to High and `reflectionMSAA` to 0, but this launch still used the old values (the game reads system.xml before the add-on loads). |
| 23:25:37 (short) and 23:26:48 | 1.4.2 | Both launches had `taa High` and `reflectionMSAA 0` in effect. The 23:26 session also had exclusive fullscreen (`windowed 0`). **The owner reports "the crazy white flashing and flashing water is back".** |

**What this rules out.** `taa Off` and `reflectionMSAA 1` are **not the cause**, or at least not the only cause: the flashing is back with both reverted.

**What is left.** These things were first in effect in the 1.4.0 runs and are still in effect now. They are the prime suspects:
1. **The NVIDIA driver profile:**
   - V-Sync forced on.
   - G-SYNC allowed.
   - G-SYNC mode "fullscreen and windowed".
2. **Preset K in actual gameplay.** It was forced at 23:06 with almost no play afterwards.
3. `dlssSharpen 0`. It was 0.35 before; DLSS 2.5.1+ ignores the NGX sharpness parameter, so this is unlikely to matter.
4. `sharpenIntensity 0` (TAA sharpening; under DLSS, probably unused).
5. `vSync 0` and `tripleBuffered false` in the game, with V-Sync from the driver.

These were present since 1.0.0 and are untested either way:
- DLSS on at all.
- The 310.9.1.0 DLL.
- The DLAA override.
- Water Ultra.

## 3. Everything the add-on does to DLSS (with code references)

All source is in `RDR2Max-project\src`. Line numbers are for build 1.4.2.

### 3.1 DLSS on, quality mode, sharpening: system.xml (`default_profile.hpp`, `settings_enforcer.cpp`)

`kDlssOnEntries` (`default_profile.hpp`, around lines 87-110) and `fixed_rules()` are written into system.xml on every launch while `KeepMaxSettings=1`. The file is then locked read-only (`LockSettingsFile=1`), so changes made in the game's menu do not stick.

The DLSS values:
- `dlssIndex = 2`, `dlssQuality = 2` (DLSS Quality).
- `dlssSharpen = 0.000000`.
- `fsr2Index = 0`.

The other fixed values:
- `vSync 0`, `tripleBuffered false`, `ReflexSettings kSettingReflex_Off`.
- `sharpenIntensity 0`, `msaa 0`, `fxaaEnabled false`.
- `taa High`, `reflectionMSAA 0`, `windowed 0`.

**Mapping note.** Forceflow's `rdr2_settings_parser` maps `dlssIndex` 2 to Quality, and `dlssQuality` follows `NVSDK_NGX_PerfQuality_Value`: 0 MaxPerf, 1 Balanced, 2 MaxQuality, 3 UltraPerformance, 5 DLAA.

The status line reports "game asked for 1147x480", which is exactly 1/3 of 3440x1440 (Ultra Performance). This is the **last** OutWidth/OutHeight query the hook saw, probably the game probing all modes to fill its menu. It is not proof that the game runs Ultra Performance, but it is worth checking (hypothesis H4).

### 3.2 DLL swap (`dlss_installer.cpp`, `dlss_versions.cpp`)

At launch, `dlss_installer` copies the newest `nvngx_dlss.dll` from DLSS Swapper's cache into the game folder. It only does this before NGX loads, and only after MD5, Authenticode and version checks (`dlss_installer.cpp` around lines 160-215).

- Installed now: **310.9.1.0** (58.9 MB), the DLSS 4 / transformer generation.
- The game's original DLL is kept by DLSS Swapper as `nvngx_dlss.dll.dlsss` (14.4 MB, in the game folder). The add-on would only make its own `nvngx_dlss.dll.rdr2max-backup` if no `.dlsss` existed.
- `AutoInstallDLSS=1` re-installs the newest DLL at every launch. **To test the original DLL, set `AutoInstallDLSS=0` first**, otherwise the add-on puts 310.9.1.0 straight back.

### 3.3 NGX hooks (`ngx_hook.cpp`, `ngx_params.cpp`, `ngx_params.hpp`)

**Export redirect (`ngx_hook.cpp`).** When `_nvngx.dll` (NVIDIA's driver-side NGX) loads, the add-on redirects:
- The exports that hand an `NVSDK_NGX_Parameter*` to the game (`kExportNames`, lines 22-32).
- The `*_CreateFeature` / `CreateFeature1` exports (`kCreateNames`, around lines 99-104).

**DLAA (`ngx_params.cpp: hooked_get_ui`, around lines 115-150).** This is a vtable hook on `NVSDK_NGX_Parameter::Get(const char*, unsigned int*)` (slot 12, checked by `tests/msvc_vtable_layout.cpp`).
- When the game reads `OutWidth`/`OutHeight`, or `DLSS.Get.Dynamic.Max/Min.Render.Width/Height` (`render_size_axis`, around lines 55-67), the value is raised to the output `Width`/`Height`.
- This is the same technique as DLSSTweaks' ForceDLAA.
- The result: the game renders at native resolution while believing it is in the mode set in system.xml.
- **Side effect to check:** the game may still compute its mip LOD bias and jitter phase count for the *original* ratio. If the game derives LOD bias from its own mode table rather than from the render/output sizes, native rendering with a Quality/Ultra-Performance bias means strongly negative LOD. That is a classic cause of shimmering on high-frequency surfaces such as water normal maps. DLSSTweaks has a `ResolutionOffset` / LOD-bias note about the same issue.
- The min/max dynamic render size is also pinned to native.
- Toggle: `ForceDLAA=0` gives the game's own DLSS Quality resolution.

**Preset (`ngx_hook.cpp: before_create`, around lines 107-117; `ngx_params.cpp: apply_preset`, around lines 89-110).** Just before `CreateFeature(SuperSampling)`, the add-on writes `DLSS.Hint.Render.Preset.{DLAA,Quality,Balanced,Performance,UltraPerformance,UltraQuality} = 11` (K) and reads them back. It logs "preset K set for every DLSS mode" with 6/6 read back.
- Toggle: `DLSSPreset=game`, or any letter from A-F, J, K.

**Sharpness through NGX:** the add-on does **not** override NGX sharpness. Only system.xml `dlssSharpen` is set (to 0).

### 3.4 Not DLSS, but on the same timeline

**NVIDIA profile (`nvidia_drs.hpp` `kWanted`, lines 35-39; written by `RDR2MaxSetup.exe` through UAC):**
- `VSYNCMODE` (0x00A879CF) set to Force on.
- `VRR_APP_OVERRIDE` (0x10A879CF) set to Allow.
- `VRR_MODE` (0x1194F158) set to 2, fullscreen and windowed.

The add-on re-checks the profile every 60 s and starts the helper again if it drifts (`system_profiles.cpp`, `tick()`). **`ManageNvidiaAndRtss=0` stops that, but does not undo the profile.** The profile must be reset by hand in the NVIDIA app / Control Panel (Red Dead Redemption 2 > restore), or with NVIDIA Profile Inspector.

**RTSS:** 120 FPS with passive wait (`Profiles\RDR2.exe.cfg`). It was already set like that before the add-on touched it, so it is unlikely to be new.

**Exclusive fullscreen:** `windowed 0`, since 1.4.2 only. The flashing started before it, so it is not the cause.

**ReShade:** 6.8.0 Vulkan layer. The stock effects are hidden (`EffectSearchPaths` points at an empty `Shaders\Active`), so no effects run. It is still a layer in the chain.

## 4. Logs and where to read them (owner's PC)

| File | What it tells you |
|---|---|
| `J:\SteamLibrary\steamapps\common\Red Dead Redemption 2\RDR2MaxStatus.txt` | The current or last session: the options line, each feature's status, and the log (DLAA output/render sizes, preset verification, settings reverted). It is rewritten every 10 s while the game runs; "Last updated" more than 1 min old means the game is closed. |
| `...\RDR2MaxStatus.previous.txt` | The launch before. |
| `...\ReShade.log` | Swapchain dumps. In the 23:26 session: the first two swapchains are **HDR10** (`A2B10G10R10`, `HDR10_ST2084`). From 23:27:02 on they are **SDR** (`B8G8R8A8_UNORM`, `SRGB_NONLINEAR`, flags 0x4 = `MUTABLE_FORMAT`), while system.xml says `hdr true`. Earlier sessions show the same mix (12 SDR dumps, 4 HDR). Device extensions include `VK_EXT_full_screen_exclusive` and `VK_EXT_hdr_metadata`. No errors. |
| `C:\Users\Faaiz Rabbani\Documents\Rockstar Games\Red Dead Redemption 2\Settings\system.xml` | Current settings (read-only while LockSettingsFile=1). `system.xml.rdr2max-backup` next to it is the owner's pre-add-on file. |
| `...\RDR2MaxSetup.log` | The NVIDIA/RTSS helper's last run. |

With the remote-devices tools from a project session: `device_stage_files` copies these files into the container, `device_list_dir` shows the modification times, and `device_commit_files` writes them back. system.xml is read-only, so a commit to it fails: change it through the add-on, not directly.

## 5. Hypotheses, ranked, with how to test each

Change **one thing per launch**, with the game closed. The owner launches and plays to some water (any river or lake near the start of chapter 2), then you read `RDR2MaxStatus.txt`. Options live in `ReShade.ini`, section `[RDR2Max]`, or in the overlay (Home key, RDR2 Max tab).

**H1. NVIDIA profile: G-SYNC + forced V-Sync + HDR.** This is the strongest timeline match: first active in the exact launch the complaint started, and still active. VRR in HDR can flicker brightness, and whole-screen white flashes fit "white screen".
- Test: set `ManageNvidiaAndRtss=0`, then reset RDR2's profile in the NVIDIA app (Graphics > Program settings > Red Dead Redemption 2 > Restore). Launch once.
- If the flashing stops, narrow it down: re-enable G-SYNC only (VRR mode fullscreen-only = 1) with V-Sync "use the 3D application setting", and so on.
- The fix would then be in `nvidia_drs.hpp kWanted`, followed by the helper.

**H2. Preset K (transformer) with RDR2's inputs.** RDR2's water has poor or absent motion vectors and no reactive mask, and it runs HDR. The transformer model is known to behave differently on such surfaces.
- Test: `DLSSPreset=game`, then `DLSSPreset=E` (the last CNN preset), one launch each. The status line shows which preset was verified.
- Note: with 310.x, "game" may already default to K for DLAA/Quality, so E is the decisive test.

**H3. The DLAA override (native render while the game believes Quality).** LOD bias and jitter mismatch would mostly hit water and fine detail as shimmer. It has been active since 1.0.0.
- Test: `ForceDLAA=0` (the game's own DLSS Quality).
- If this fixes it, either keep DLAA but have the game itself run its DLAA mode (if RDR2's `dlssQuality 5` is DLAA; this was the owner's original `dlssQuality` value), or pass a corrected LOD bias. Check what the game does with `dlssIndex`/`dlssQuality` 5 before relying on it.

**H4. Quality mode mismatch.** "game asked for 1147x480" is 1/3 scale. If the game really runs Ultra Performance tuning (jitter, LOD) while rendering at native, that makes H3 worse.
- Test: log every OutWidth query, not only the last one: add a short ring buffer in `hooked_get_ui` and log it in the status report. Compare with the menu's DLSS mode.
- Also try `dlssIndex 2 / dlssQuality 2` against other values through `RDR2MaxSettings.ini` fixed rules (`kDlssOnEntries`).

**H5. DLSS DLL 310.9.1.0.**
- Test: `AutoInstallDLSS=0`, then restore the game's original DLL: rename `nvngx_dlss.dll` to `nvngx_dlss.dll.310` and copy `nvngx_dlss.dll.dlsss` to `nvngx_dlss.dll`. DLSS Swapper can also do this. Keep the preset at `game` for this test, because old DLLs don't know preset K.

**H6. HDR path.** system.xml says HDR on, but from about 8 s after launch the swapchain is SDR 8-bit. A DLSS HDR/exposure mismatch gives white speckles or flashes on bright highlights (sun on water).
- Test: turn HDR off in the game's menu. This needs `LockSettingsFile=0`, or HDR has to be added to the profile; the profile does not set HDR now.
- Also check whether Windows HDR is on when the game starts. The HDR to SDR swapchain switch suggests the game falls back.

**H7. Water Ultra settings from the max profile** (`waterQuality`, `waterRefractionQuality`, `waterReflectionQuality` Ultra; `waterSimulationQuality 4`).
- Test: edit `RDR2MaxSettings.ini` (game folder) back to the owner's High / 3 values and launch.

**H8. Low-probability items:**
- `dlssSharpen 0` (was 0.35).
- `sharpenIntensity 0`.
- `vSync 0` / `tripleBuffered false`.
- The RTSS cap.
- The ReShade layer itself. To test it, rename `RDR2Max.addon64`, or uninstall ReShade for one launch. Note that this also removes the DLAA override and the preset, so test H2/H3 first.

**Suggested order:** H1, H2 (E), H3, H6, H5, H7, H4.

H1 and H2 are cheap and can be told apart in two launches. If neither helps, H3 is the main add-on-specific suspect.

## 6. Already ruled out or checked

- `taa Off` / `reflectionMSAA 1`: reverted in 1.4.1 and the flashing still happened (23:26 session). Not the sole cause. Both are opt-in now (`ForceTaaOff`, `ReflectionMSAA2x`, default 0). Don't force TAA off again without the owner's say-so.
- ReShade errors: none in `ReShade.log`.
- Preset write: works (6/6 hints read back).
- DLAA: works ("output 3440x1440 ... rendering at native").
- The DLL: valid signature and MD5.
- The 3840x2160 "output" line: the game probes other sizes. It was there in every run since 1.0.0.
- Exclusive fullscreen (1.4.2): introduced after the flashing started.

## 7. Not done (paused or queued, for whoever continues)

- **A DLSS-off build (1.4.3 draft) was written and then thrown away on the owner's instruction**, so nothing that turns DLSS off was installed. The installed build is **1.4.2** and the source in `RDR2Max-project` matches it.
- **Paused:** exclusive fullscreen surviving alt-tab. Research so far:
  - ReShade's `create_swapchain` event can set `desc.fullscreen_state`, which chains `VkSurfaceFullScreenExclusiveInfoEXT` ALLOWED.
  - The game enables `VK_EXT_full_screen_exclusive` itself (see `ReShade.log`), so this is valid.
  - The `set_fullscreen_state` event can observe or block changes.
  - The ReShade 6.8.0 sources used for this are `source/vulkan/vulkan_hooks_swapchain.cpp` (lines 205-252) and `source/dxgi/dxgi_swapchain.cpp`.
- **Queued (owner's request):** pin RDR2.exe to the X3D CCD (V-Cache cores). Detect the CCD with the larger L3 via `GetLogicalProcessorInformationEx(RelationCache)`, set the process affinity from the add-on at start as an option, and log it.
- The Steam launch option for the purge guard is still not set by the owner.
