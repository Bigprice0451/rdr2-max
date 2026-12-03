**Current build 1.5.19.** Story Mode applies Max and Optimized from the RDR2 Max overlay. See [live graphics implementation and verification](re/live-quality.md), [update compatibility](README.md#update-compatibility) and the [player installation notes](release/RDR2%20Max%20-%20Readme.txt). The idle Quick Saves gallery now reuses its cached entries. Build the five release targets and use `tools/package_nexus.py` to produce the drag-and-drop ZIP.

# RDR2 Max addon: handoff notes

Build 1.5.18 (2026-12-03): **Quality preset: Max / Optimized**, two radio buttons ("Quality preset") under "Keep every setting at max" in Graphics settings (owner: keep the mod's settings as the default, add the optimized settings from the r/PCRedDead post "RDR2 overall recommended graphical settings" (yn4jhz, believed Digital Foundry), "leaning towards always increasing the setting over medium"; no MSAA, reflection MSAA 2x, ignore its DLSS and sharpening advice; a restart is fine). Option `GraphicsPreset` = `max` (default) | `optimized` in ReShade.ini.
- **Data:** `kOptimizedProfileBody` in `src/default_profile.hpp` (28 entries, comment lists each post value and the value used). Tree Tessellation: the post says Off, the owner said keep it ON (2026-12-03), so it is not in the list and stays true. Reading of "lean higher": every post "Medium" becomes High (Lighting, Reflection, Water, Near Volumetric Resolution, Water Reflection/Refraction, Fur); its High/Ultra/Off values are used as given; Volumetrics "High or Medium" -> High; Water Physics "3/4 or 2/4" -> 3. Slider mapping (Forceflow's parser ranges): Geometry LOD 0..5 -> `lodScale` 0.75 + 0.05*n (3 -> 0.9); Grass LOD 0..10 -> `grassLod` 0.5 + 0.25*n (6 -> 2.0, 10 -> 3.0 = max). The post was read from the owner's paste (reddit is blocked from cloud and browser tools).
- **Mechanism:** `settings_xml::overlay(base, overrides)` (portable, unit tested) lays the list over the editable profile, so unnamed settings keep RDR2MaxSettings.ini's value; `settings_enforcer.cpp` `preset_profile()` does this before `merge_fixed`, and `fixed_entries()` forces reflection MSAA 2x while Optimized. Fixed rules still win (DLSS, msaa 0, FXAA off, sharpening 0, refraction High). The status line says "Optimized preset" or "max profile".
- **Restart:** system.xml is read by the game before the add-on loads, so a switch is written at once (and the file kept that way) but shows from the next start. `g_launch_graphics_preset` (addon_main.cpp) holds the preset at load; while the choice differs the overlay shows an amber "Restart the game to switch to ..." line. Disabled (greyed) while "Keep every setting at max" is off.
- Tests: `test_settings_xml` checks every Optimized entry exists once in the v37 fixture, none is a fixed rule, overlay keeps unnamed values, and the merged result has msaa 0, sharpenIntensity 0, reflectionMSAA 1, lodScale 0.9. 429 checks; `tests/run_tests.sh` ALL CHECKS PASSED.
- Not verified in game (owner tests): the FPS gain and that the game accepts lodScale 0.9 / grassLod 2.0 without snapping (it shows them as slider notches in its menu).
- Rollback: `RDR2Max-project\build\previous\RDR2Max-1.5.17.addon64`.

Build 1.5.17 (2026-12-03): **Skip intro videos**, a toggle in a new "Startup" section at the top of the Settings tab (owner: skip "the rockstar logo ... and the intro informational" screens). Option `SkipIntroVideos`, default on. Files: `src/intro_skip_rules.hpp/.cpp` (portable: signature, stub machine code, which paths to skip, startup window; unit tested, the test executes the stub on x86-64 Linux), `src/intro_skip.hpp/.cpp` (Windows: scan, verify the import slot is bink2w64!BinkOpenWithOptions, install, hook, uninstall), `src/code_patch.hpp/.cpp` (new: `allocate_near` and `swap_atomically`, moved out of `cloth_rate.cpp` unchanged except a length parameter, now shared), `Feature::IntroSkip` status/summary row.
- **Reverse engineering (RDR2 1.0.1491.50, snapshot `RDR2Max-project\re\rdr2_image.bin`, image base when dumped 0x7ff76e120000):** the startup is a data-driven UI flow (`boot_flow`, `boot_flow/boot_launcher_flow`, states such as `legal_screen` and `account_picker` checked at +0x22caa60 / +0x22ca958; flows and `startup.meta` live in encrypted RPF8 archives, so they were not read). Its videos are shown by `uiBinkMovieDisplayBehavior`. All Bink movies are opened by one wrapper (+0x298e6ac; callers: the UI movie loader +0x1dd180, which formats `common:/movies/%s` and loads the file into memory, and a generic loader +0x12976d0). Its only call to `BinkOpenWithOptions` is at +0x298e7f1 with RDI = the open-parameters struct whose first 256 bytes are the path. Right after, the wrapper stores `HBINK->Frames` (+8) as its end frame (`[obj+0x1a0]`), and its update (+0x29913b4) marks the movie finished when Bink's frame counter (+0x10) reaches it (unless looping). Known movie paths in the exe: `common:/movies/RDR2_Launch_Standalone_Clean_2K/4K` (landing page background).
- **Patch:** while starting, the 6-byte `call [slot]` becomes `call stub; nop` (atomic swap). Stub: `mov r9, rdi; mov rax, hook; jmp rax`. The hook calls the real function, logs the path, and for a startup video sets `Frames = 1`. Landing-page video or 3 minutes -> original call restored.
- **Not verified in game** (owner tests): that the Rockstar logo goes through this path (the log line "Intro skip: skipped common:/movies/..." will show its name), that one frame is enough for the flow to continue, and the legal screens: they look like timed UI screens, not videos; if they still show, the log tells whether any video was involved, and the next step is the `boot_flow` state machine (no code for it yet). If startup misbehaves: untick it or `SkipIntroVideos=0`.

Build 1.5.16 (2026-12-03): **fixes the game crashing whenever the overlay opens (Home)**, at the intro videos or in game. Present since 1.5.12.
- **Cause (proven):** 1.5.12's tab-order code called `ImGui::GetItemRectMin()` through ReShade's ImGui function table. That function returns an `ImVec2` by value, which section 5.4 forbids: ReShade's ImGui is MSVC-built and returns `ImVec2` (a type with constructors) through a hidden result pointer in RCX, while the MinGW-built add-on expects it in RAX and passes no pointer, so ReShade wrote 8 bytes through whatever RCX held. Rockstar's crash reporter dumps (`%LOCALAPPDATA%\Rockstar Games\Red Dead Redemption 2\CrashLogs\reports\*.dmp`; Windows' own Event Log and WER have nothing for RDR2) all show an access violation writing address 0x2 at ReShade `dxgi.dll`+0x2e7af4, with `RDR2Max.addon64`+0x2b1f3 (1.5.15) / +0x307b (1.5.13) as the caller; in the 1.5.15 binary +0x2b1f3 is the return address of `call *0x968(%rax)` (the table's `GetItemRectMin`) right after `BeginTabItem("Settings")`.
- **Fix:** `last_item_left_x()` in `addon_main.cpp` calls the table entry with MSVC's convention (`ImVec2 *(*)(ImVec2 *result)`), as `reshade_abi.hpp` does for ReShade methods; an MSVC/clang-cl build calls it normally. Disassembly of the new build confirms RCX = a stack `ImVec2` before the call. `clang -target x86_64-pc-windows-msvc` confirms MSVC returns such a struct through RCX.
- **Guard:** `tests/run_tests.sh` now lists every `IMGUI_API ImVec2/ImVec4 Name(` in `imgui.h` (19 functions) and fails if any source line calls one, except lines marked `abi-checked`. The old code fails it; the new passes.
- Rollback: `RDR2Max-project\build\previous\RDR2Max-1.5.15.addon64` (still has the crash).

Build 1.5.15 (2026-12-03): **Perfect hunting**, a live toggle in a new "Gameplay" section of the Settings tab (owner: "every game that you shoot be a 3 star game regardless, including its skin ... all the meat gotta be perfect too"). Option `PerfectHunting`, default on. Files: `src/hunting_rules.hpp/.cpp` (portable, unit tested: which peds count as wild game and what to write), `src/perfect_hunting.hpp/.cpp` (Script Hook script + status), `src/script_hook.*` (new: `add_script` registers extra script fibers with `scriptRegisterAdditionalThread` right after the Quick Saves script; `get_all_peds` wraps `worldGetAllPeds`), `Feature::Hunting` status/summary row.
- **Mechanism:** every 250 ms on its own script fiber (independent of Quick Saves, which can block up to 60 s in a save), for each loaded ped that is an animal, not human/player, not owned (`_GET_ACTIVE_ANIMAL_OWNER`), not the player's current/last/saddle horse, not legendary (`_GET_ANIMAL_RARITY` 2), not skinned and with a valid quality: `_SET_PED_QUALITY` -> 2 (PQ_HIGH, 3 stars), `_SET_PED_DAMAGE_CLEANLINESS` -> 2 (PERFECT), `_SET_PED_DAMAGED` -> false, each only when different. The game computes pelt and loot from cleanliness + skinning quality (derived from ped quality) at skin/loot time (`_COMPUTE_SATCHEL_ITEM_FOR_PED_CARCASS`, `_COMPUTE_LOOT_FOR_PED_CARCASS`). Hashes and enums from alloc8or's RDR3 native DB. Skipped in Red Dead Online and on loading screens.
- **Not verified in game** (owner tests): that the game reads the values at skinning time rather than latching them at death (if pelts still come out poor after a bad shot, the fix is to also handle the carried carcass / pelt entity, e.g. `_SET_ENTITY_CARCASS_TYPE`), and how the HUD shows it. Check `RDR2MaxStatus.txt` for "Perfect hunting: Active" with a growing "animals upgraded" count. If something misbehaves: untick it (instant) or `PerfectHunting=0`.

Build 1.5.14 (2026-12-03): **Smooth cloth physics (60 Hz)**, a live toggle at the top of Graphics settings (owner: cloth "run at a very low rate", wants 60 fps cloth that doesn't overspeed, must be a live switch). Option `Cloth60Hz`, default on. Files: `src/cloth_patch.hpp/.cpp` (portable: signature, cave machine code, atomic-window maths, rate model; unit tested, the test executes the cave on x86-64 Linux), `src/cloth_rate.hpp/.cpp` (Windows: scan, allocate near, atomic install, on/off byte, verify), `src/code_scan.hpp/.cpp` (executable-memory signature scan, now shared with `letterbox.cpp`, which was refactored to use it with no behaviour change), `Feature::Cloth` status/summary row.
- **Reverse engineering (2026-12-03, RDR2 1.0.1491.50, from a read-only ReadProcessMemory snapshot of the running game; the on-disk .text is encrypted):** cloth manager singleton at RDR2.exe+0x5b2b990, tuning `platform:/cloth/clothmanagementtuning.ymt` (7 distance floats). Per-frame instance loop at +0x2d272f0: if the global throttle byte (+0x3cff12e, 1 in the shipped exe) is set, instance+0x218 is a countdown: `left = countdown - frame_dt` (frame dt at +0x59b393c); `left > 0` -> store it and set instance flag 0x100000 (skip; the sim task at +0x2d29ad0 checks it and returns); else reset to 0.025f (`C7 80 18 02 00 00 CF CC CC 3C` at +0x2d27671) and kick the sim task (+0x2d2722c -> +0x2d28a5c -> +0x2d29ad0 -> +0x29fa3dc -> ... -> integrator +0x28cb374). The integrator is Verlet with a fixed dt: `x' = x + 0.95*(x - x_prev) + a*(w*1/60)^2`, 1/60 at +0x36511f0 used nowhere else. So stock cloth steps 30-40/s (reset discards remainder) at 1/60 s per step.
- **Patch:** the reset becomes `countdown = max(left + 1/60, 0)` (fixed-rate accumulator), giving 60 steps/s at >= 60 FPS, every frame below; never faster than real time. 5-byte jmp at the reset into an RWX page allocated within 2 GB; cave = `cmp byte [enabled],0; je stock; addss xmm0,[1/60]; maxss xmm0,[0]; movss [rax+field],xmm0; jmp back; stock: <original 10 bytes>; jmp back`. The jmp is written with one `lock cmpxchg` of the aligned 8- (or 16-) byte block holding it, so a running game thread never sees half an instruction. Installed once (only when the option is on), never removed; the checkbox flips the cave byte immediately (`cloth_rate::set_enabled_live`) and the worker re-syncs it each tick.
- **Not verified in game** (owner tests): the look, CPU cost, Arxan reaction to this code region (letterbox patches survive, so code patching in general does). Check `RDR2MaxStatus.txt` for "Cloth physics 60 Hz: Active" and the log line "Cloth 60 Hz: patched the cloth timer at RDR2.exe+0x2d27671". If the game misbehaves: untick it (instant) or `Cloth60Hz=0`.
- Open questions: whether character clothing (coats) uses this path; the instance+0x208 int passed to the integrator is the constraint iteration count (unchanged). Snapshot tooling: `RDR2Max-project\re\dump_rdr2.ps1` (read-only image copy) on the PC.

Build 1.5.12 (2026-12-03): **the "RDR2 Max" tabs can be dragged into either order, and the first one opens at startup** (owner: drag Quick Saves in front of the settings tab and the mod should start on Quick Saves; drag it back and it reverses). `draw_overlay` uses `ImGuiTabBarFlags_Reorderable`, submits the tabs in the saved order (ImGui takes that as the starting order and selects the first tab), reads each tab's x with `GetItemRectMin` right after `BeginTabItem`, and when the dragged order differs from the saved one sets `QuickSavesTabFirst` and writes the config. Nothing runs unless the overlay is open. The tab bar's own order is not saved by ImGui/ReShade, hence the option. Checked headless against Dear ImGui 1.92.5 (ReShade 6.8's version): launch on Settings, drag Quick Saves left (saved once), relaunch opens Quick Saves, drag back, relaunch opens Settings.

Build 1.5.11 (2026-12-03) stops Quick Saves showing as "(Autosave) ..." (owner: "why are quick saves marked as auto saves, permnaa fix pls make sure this never happens again"). Cause: RDR2 titles every save made through its save function "(Autosave) <mission> (<percent>)", so the header of a Quick Save carries that prefix too, and the library showed the game's title as is. They were always classified correctly (Quick Saves list, `Entry::kind`). Fix: `save_library::library_title` drops a leading "(Autosave)" (any case, plus spaces) for display; it is applied wherever a title enters the UI: `add` (new entries and the "Saved:" line), `list` (existing entries, so saves already in the library are fixed too) and the "Last load" journal line. Rule: Quick vs Auto comes only from which list an entry is in, never from the game's title. entry.ini and the save bytes keep the game's title unchanged, and the game's own Load menu still shows "(Autosave)" because that is inside the save file, which is never edited. Regression tests: `library_title` cases plus a Quick and an Auto entry made from an "(Autosave)" save.

Also in 1.5.11: **Auto Saves that "failed" or took forever** (owner: "auto saves sometimes take forever ... why auto saves sometimes fail"). Evidence from the 2026-12-02 18:37 session: an Auto Save was reported done by the game at 19:17:11 and logged "the game saved, but no new save file appeared" at 19:17:41 (the 30 s wait), but SRDR30015 was written at 19:18:24, 73 s after the game stopped reporting it pending. So the game queues the save and writes it later; we gave up too early. Fix: the wait for the new file is `save_slots::kSaveFileWait` (180 s, used as `kCopyTimeoutMs`); the failure text now says the game wrote no file within 3 minutes. The panel says the game is writing the save and may take a minute or more. "Takes forever" is otherwise the game refusing saves: the 16- and 14-minute gaps in that session were mission time (GET_MISSION_FLAG), when RDR2 does not allow saving. The Auto Save line now says which reason it is waiting on ("Due: waiting until the game allows saving (a mission is in progress)"). Tests: kSaveFileWait floor, and `is_new_save` with the same slot and size written 73 s after start.

Build 1.5.10 (2026-12-02) is a second overhead pass (owner: "more overhead reduction please", "leave no stone unturned!"). Every feature unchanged.
- **NGX GetUI hook (render path, called for many names per frame):** `render_size_axis` now rejects any name that does not start with "Out" or "DLSS.Get.Dynamic." with one or two byte compares before the six `strcmp`s, so names DLAA does not care about cost one compare. Unit tests cover look-alike names ("O", "Out", "OutWidthX", "DLSS...Depth").
- **NGX parameter blocks:** `hook_parameter_object` checks the published vtables lock-free (`original_for`) before taking `g_install_mutex`, so the game asking for parameter blocks repeatedly never takes a lock after the first one.
- **Quick Save keys (render thread):** per frame it is now one `GetAsyncKeyState` per assigned key and nothing else; the foreground-window check runs only on the frame a key goes down. Kept on the render thread on purpose: polling from the 50 ms script loop could miss a short tap.
- **system.xml watch (worker):** the file time is read once a second instead of every 250 ms tick (`kStampCheckIntervalMs`); a requested apply still runs at once.
- **Smaller DLL:** MinGW Release builds use `-ffunction-sections -fdata-sections`, `-Wl,--gc-sections` and `-s`. The add-on drops from 4.3 MB to 2.0 MB (the ~560 KB of DWARF debug sections were mapped into the game); Setup 1.4 MB to 0.3 MB, Guard 1.4 MB to 0.27 MB. Exceptions use .pdata/.xdata, which the linker keeps.
- **Checked and left alone (already at the floor):** Social Club filters only run for Social Club's own calls and do one compare; the worker (lowest priority, 250 ms) does a few compares per tick, Rockstar module scan every 30 s after 3 min, CPU lock check every 10 s (one syscall, topology cached), HDR status every 5 s, DXGI only on monitor/HDR change; the save script wakes every 50 ms and asks the game every 500 ms; startup backup compares file times and sizes, not contents. No new threads.
- **What cannot go lower without losing features:** the `reshade_present` callback itself (a few atomic loads, 1–3 key reads, two tick reads), the NGX GetUI hook (needed for DLAA), the subclass procedure on Social Club's window procedure (needed to hide Home), and RenoDX/ReShade themselves, which are not ours.

Build 1.5.9 (2026-12-02) adds the **X3D CCD lock** (owner: "also ensure x3d ccd lock"). Option `PinToX3DCcd` (default on, "CPU" section). `cpu_affinity::apply_at_startup` (start_core, before the worker) reads the L3 caches with `GetLogicalProcessorInformationEx(RelationCache)`; `ccd_pick::pick` (portable, unit-tested) chooses the L3 that is at least 1.5x every other (96 MB V-Cache vs 32 MB on 7950X3D/7900X3D/9950X3D/9900X3D) and `SetProcessAffinityMask` locks the game to its logical processors (threads made later inherit it; existing threads are moved). Single-CCD chips, equal CCDs or a V-Cache CCD outside processor group 0: no lock, said in the status line. The worker re-checks every 10 s (one `GetProcessAffinityMask`) and re-locks if something widened it (logged); turning the option off restores every core right away. Status line "X3D CCD lock". Not yet run on the owner's PC.

Build 1.5.8 (2026-12-02) cuts overhead (owner: "optimize the mod completely I want 0 overhead from it"). Audit of everything that runs per frame or in the background:
- **Biggest cost, fixed:** since 1.5.4 the save toast kept `addon_event::reshade_overlay` registered all the time. ReShade's `runtime_gui.cpp` skips its whole ImGui frame ("Early-out to avoid costly ImGui calls") only when no add-on has that event, so ReShade built and rendered an ImGui frame on every game frame. Now `update_toast_registration` (addon_main.cpp, from `reshade_present`) registers it only while `quick_save::notice_showing()` (lock-free) is true, i.e. a few seconds per save, and unregisters it after. RenoDX does not use that event, and the owner's `ShowFPS=2` only shows with the overlay open, so with no toast ReShade's early-out applies again.
- **Render thread per frame, now lock-free:** `quick_save::on_present` took `g_mutex` every frame to see whether an Auto Save wants a thumbnail; `g_capture_for_auto` is now atomic and the mutex is taken only during an Auto Save capture. What is left per frame: up to 3 `GetAsyncKeyState` for the Quick Save keys, a foreground-window check, two `GetTickCount64` compares. `match_peak_tick` no longer calls `QueryDisplayConfig` on the render thread; it reads the worker's cached Windows HDR state (`g_windows_hdr`).
- **Game script thread:** the Quick Saves script woke every game frame; idle it now waits 50 ms (`kIdleWaitMs`) and asks the game whether saving is allowed every 500 ms instead of 200 ms (asked again at the moment of saving anyway). Saving itself still polls every frame.
- **Background:** the worker thread runs at `THREAD_PRIORITY_LOWEST`, so it never takes CPU from the game's threads. The NVIDIA/RTSS profile check (loads NVIDIA's whole profile database) runs at launch, when the option is turned on and after a fix, not every minute: driver profile changes apply only at the next launch anyway. The Social Club module snapshot runs every 2 s for the first 3 minutes, then every 30 s.
- Not measured in game (the owner tests the game). Literal zero isn't possible while the features run: the DLAA/preset hooks run when the game calls NGX, the Social Club filter when Social Club reads the keyboard, and the black-bar patch is a one-time memory change with no running cost.

Owner's RenoDX choices (2026-12-02, in `[renodx-preset1]` of ReShade.ini, RenoDX's own keys): `ColorGradeSaturation=53` ("increase saturation by 6%": RenoDX multiplies by value x 0.02, so 53 = 1.06x; default 50), `ToneMapUINits=94`. Set in the file, not enforced by code; the RenoDX tab can change them.

Build 1.5.7 (2026-12-02) calibrates RenoDX's **Peak Brightness to the owner's screen** (owner: "MAKE SURE THE HDR IS CORRECTLY CALLIBRATED FOR MY SCREEN"). Option `MatchPeakToScreen` (default on, checkbox in the HDR section). `display_hdr::query` (`src/display_hdr.cpp`) asks DXGI (`IDXGIOutput6::GetDesc1`, dxgi.dll loaded at run time, so the import table is unchanged) for the game window's monitor: MaxLuminance, MaxFullFrameLuminance, MinLuminance, HDR10 colour space, plus the monitor's friendly name from the display configuration. These come from the EDID, or from the Windows HDR Calibration app's profile when one is applied. `match_peak_tick` (render thread, every 5 s; DXGI is asked again only when the game's monitor or the Windows HDR state changes, or "Read again" is pressed) writes `hdr_mode::peak_for_screen(MaxLuminance)` (rounded; reports under 100 or over 10000 nits are ignored, unit-tested) to `[renodx-preset1] ToneMapPeakNits` and to the running struct (`peak_white_nits`, index 1), so it is live. Every read is logged ("HDR mode: screen ... reports peak ..."). Game brightness and UI brightness stay at what the owner chose (203 = BT.2408 reference white). Untested in game.

Build 1.5.6 (2026-12-02) makes the UI brightness slider **live** (owner: "make it live pleaaase"). RenoDX has no API for other add-ons, but every RenoDX setting is copied into one global struct, `ShaderInjectData shader_injection` (`src/games/rdr2vk/shared.h`, 21 floats; ReShade.log confirms "with slot count 21" for the installed v0.2026.1201.257), which RenoDX pushes to the GPU at every pipeline bind. `renodx_live::locate` (`src/renodx_live.cpp`) scans RenoDX's writable sections for that struct by the values RenoDX loaded (ToneMapType, ToneMapGameNits, ToneMapUINits from `[renodx-preset1]`, defaults 2/203/203) plus range checks (`hdr_mode::find_injection` / `injection_plausible`, unit-tested), and uses it only when exactly one struct matches. The slider then writes `graphics_white_nits` (index 3) every frame while dragging and saves the key on release. Once a second the key is re-synced from the running value, because RenoDX saves all its settings from its own (now stale) copies when any RenoDX slider moves. RenoDX's own slider only shows a change made in RDR2 Max after the next launch. If the struct isn't found (0 or 2+ matches, e.g. a RenoDX update changed the layout), the status log says so and the slider falls back to the 1.5.5 behaviour (saved, applies from the next launch). Re-check `shared.h` when RenoDX is updated.

Build 1.5.5 (2026-12-02) adds a **UI brightness** slider (owner: "ADD A UI BRIGHTNESS SETTING ... SHOULD BE A SLIDER") to the HDR section, shown with Psycho V. It is RenoDX's own "UI Brightness" (`[renodx-preset1] ToneMapUINits`, nits, default 203, 48-500, values from RenoDX `src/games/rdr2vk/addon.cpp`), read from and written to that key only, so RDR2 Max keeps no second copy to fight the RenoDX tab. RenoDX loads its settings once at DLL attach (`utils/settings.hpp` `Use`), so the slider applies from the next launch; the RenoDX tab's slider is live. RenoDX saves all its values whenever one of its own sliders changes, which overwrites an unapplied change made in RDR2 Max (said in the tooltip). `hdr_mode::ui_nits_in_effect` is unit-tested.

Build 1.5.4 (2026-12-01) adds three things after the owner's first session with saving working (14:20-15:34 local, all saves made through Script Hook): (1) an on-screen **save toast** like the Death Stranding mod's, shown while playing for Quick Save, Auto Save and refused/failed saves (section 6.11, "Save toast"); (2) the fix for **HDR looking washed out after Alt+Tab**: RDR2's NVIDIA profile now sets "Vulkan/OpenGL present method" to "Prefer layered on DXGI Swapchain" (section 6.7); (3) a fix for **every other save being reported as "no new save file appeared"**: RDR2 stamps its slot files with whole seconds, so a save finishing within its start second looked older than the save (section 6.11). The status log also gets one "Fullscreen: RDR2 created its swapchain ..." line per swapchain.

Build 1.5.3 (2026-12-01) fixes a startup freeze: 1.5.1/1.5.2 loaded `ScriptHookRDR2.dll` with LoadLibrary from the worker thread after the game had started, and the game froze at startup (Script Hook's log stopped at "INIT: Started"). Now the game loads Script Hook at startup the standard way, through Script Hook's ASI loader (`dinput8.dll`) and a new empty plugin, `RDR2MaxScriptHook.asi` (section 6.11). Build 1.5.2 moved Quick Saves into a tab inside the "RDR2 Max" overlay window, because the separate overlay window of 1.5.0/1.5.1 did not show up as a tab on the owner's install (section 6.11). Build 1.5.1 was 1.5.0 plus one change: the add-on loads `ScriptHookRDR2.dll` itself, so no ASI loader is needed (section 6.11). Build 1.5.0 added two owner requests on top of 1.4.5, which it includes unchanged: a **Quick Saves** tab (a port of the owner's Death Stranding "Director's Cut QuickSaves" mod, section 6.11) and an **HDR mode** switch with RenoDX's **Psycho V** tonemapper on by default (section 6.12). Neither touches the DLSS, NGX or water code. Both are built and unit-tested but **not yet run in the game**.

Build 1.4.5 makes Water Reflection Quality High by default. The installed profile also uses High after the owner confirmed stable swamp water at Maclean’s House. High refraction remains a fixed rule. The previous dock test alone did not cover muted water-color changes. Captured red water in the swamp was a separate observation; its causal connection to focus changes is unproven.

Fullscreen recovery is in `src/fullscreen.cpp`. The ReShade swapchain callback in `src/addon_main.cpp` observes the Vulkan/D3D12 output requested for the game's sgaWindow. The worker passes focus, key state and presentation observations to `src/fullscreen_recovery.hpp`. Its single-attempt recovery and confirmation paths are exercised in `tests/test_main.cpp`. A request is logged separately from a return to the previous output. Compare ReShade.log color spaces before, during and after a focus cycle on the HDR setup.


Build 1.4.4 enforces High water refraction in the fixed rules, including for older profiles. Build 1.4.3 first used High water refraction for the Vulkan/DLAA flashing issue. See [the dock test and upgrade instructions](DLSS-FLASHING-HANDOFF.md). On this PC, the installed ReShade.ini has ProtectModFiles=0 because the purge mirror targets the C: drive. Existing backup files were left in place. The version history below describes earlier builds.

This file is for whoever continues the work, a person or another AI agent.
It says what exists, where it is, how it works, how to build and test it,
what is proven and what is not, and what the risks are. README.md is the
user-facing guide (install, features, options). Read both before changing
anything.

Last updated: 2026-12-01.

---

## 1. Goal (the owner's words, summarised)

A ReShade add-on (`.addon64`) for Red Dead Redemption 2 that keeps working
after game updates (no hard-coded addresses) and:

1. removes the cutscene / cinematic-camera black bars at native resolution (the owner plays at 3440x1440 ultrawide),
2. keeps every graphics setting at max, because the game keeps resetting them,
3. switches between Vulkan and DirectX 12 (a restart is fine) while the settings stay at max,
4. uses the newest DLSS DLL that the DLSS Swapper app has downloaded,
5. has a toggle to force DLAA, and (2026-12-01) a switch between DLAA and DLSS Quality for when DLAA costs too much,
6. has a polished in-game UI (a tab in the ReShade overlay),
7. stops the Rockstar (Social Club) overlay from opening. Both it and ReShade use Home, and the owner never uses Rockstar's overlay. They first asked to move it to F10, then said to disable it.
8. forces DLSS render preset K for every DLSS mode (asked for on 2026-12-01).
9. the owner's graphics rules (2026-12-01), which win over "max": base MSAA off and reflection MSAA 2x at most; TAA completely off, and TAA sharpening and DLSS sharpening off; in-game V-Sync off and triple buffering off; NVIDIA Reflex permanently off. If the game ever changes one of these, the add-on must notice, put it back and log it.
10. G-SYNC on and working at driver level, with V-Sync done by the NVIDIA driver only (never in-game), and a 120 FPS cap in RTSS with passive waiting. All of this must be done and kept by the add-on itself, not by one-off manual changes (owner, 2026-12-01).
11. hide ReShade's stock effects the owner does not use (Daltonize, Deband, DisplayDepth, LUT, UIMask...).
12. survive the Rockstar launcher, which (owner, 2026-12-01) periodically deletes third-party files from the game folder: when RDR2 is launched from Steam, check the mod files first, restore missing ones from somewhere safe, then start the game.

Other standing wishes of the owner:
- Fail safely and say clearly what failed. Never write blindly.
- Be honest about what is verified and what is not.
- Keep a copy of the work on the owner's PC, with this handoff file, so another agent can carry on if a session ends.
- Story mode only. Never use this in Red Dead Online.

---

## 2. Current state (2026-12-01)

| Item | State |
|---|---|
| Current build | **1.5.4** (toast, HDR after Alt+Tab, whole-second save stamps; 312 unit checks pass). **1.5.3**, first run 2026-12-01 14:20 local: Script Hook loaded at startup through the ASI loader, Quick Save and Auto Save worked. Quick Saves tab (6.11) and HDR mode / Psycho V (6.12), plus everything in 1.4.5. `tests/run_tests.sh` passes (307 unit checks, the NGX and ReShade API vtable slot checks, export/import checks, the `.asi` import check). Not yet run in the game. Game folder needs, for saving: `ScriptHookRDR2.dll` (installed 2026-12-01, sha256 3ac29fbe8c92b664e358f7d4f0af2ec9f1ca674885975087ef76bd98bf972a4c), `dinput8.dll` (Script Hook's ASI loader, same official zip, sha256 956fb3765572d00f6c08bcae11e9856a00a68107464a87b6ccc6c1ffed46b88a) and `RDR2MaxScriptHook.asi`. Copies of the two third-party DLLs and `renodx-rdr2vk.addon64` are in `/mnt/project-files/rdr2-max-addon-runtime/`. Windows HDR is on for the Dell AW3423DW |
| All five features + overlay UI | Written, builds with no warnings in our sources |
| `tests/run_tests.sh` | Passes (212 unit checks + vtable slot checks + export/import checks of the add-on, the setup helper and the guard) |
| Addon installed on the PC | Yes: `J:\SteamLibrary\steamapps\common\Red Dead Redemption 2\RDR2Max.addon64` (build with the status report file, 1.1.0) |
| Run inside the game | **Once, 2026-12-01 03:09 UTC (first launch, build 1.0.0).** See "First in-game run" below |
| ReShade version on the PC | 6.8.0.2155, loaded from `C:\ProgramData\ReShade\ReShade64.dll` (Vulkan layer). Add-on support works |
| Current build | **1.4.2** (owner's request 2026-12-01: force exclusive fullscreen): fixed rule `windowed = 0` (0 fullscreen, 1 windowed, 2 borderless; the game was on 2), option `ForceExclusiveFullscreen` (default on). The NVIDIA profile keeps G-SYNC "fullscreen and windowed", which covers exclusive fullscreen too and still works if the option is turned off, and changing it would need another UAC prompt. **1.4.1** (installed 2026-12-01 04:22 UTC; first launch 23:22 local logged "reverted taa: Off -> High" and "reverted reflectionMSAA: 1 -> 0". The game reads system.xml before the add-on loads, so that launch still used the old values and the next one is the first clean one; owner not yet confirmed the water is fixed), built after the water / white-screen report, see the incident row below: TAA and reflection MSAA 2x made opt-in (`ForceTaaOff`, `ReflectionMSAA2x`, both off); the defaults are now `taa High` and `reflectionMSAA 0`, the values the game had before the add-on. **1.4.0** (run twice, 2026-11-30 23:10 and 23:13 local): purge protection, backup in `%LOCALAPPDATA%\RDR2Max\files` + `RDR2MaxGuard.exe` Steam launch wrapper (6.10); base MSAA and FXAA added to the fixed rules. **1.3.0** (installed 2026-12-01, not yet run in the game): the owner's graphics rules as fixed entries that win over the profile (6.2), "Max settings: reverted name: old -> new" log lines, DLAA / DLSS Quality switch, NVIDIA profile + RTSS cap kept by the add-on through `RDR2MaxSetup.exe` (6.7), stock ReShade effects hidden (6.8). 1.2.0: forces DLSS preset K (section 6.5b, not yet run in the game). 1.1.0: adds the status report file, a version resource (ReShade showed "v0.0.0.0" before), fixes the doubled `[RDR2 Max] [RDR2 Max]` log prefix, and adds the Rockstar overlay filter (section 6.6) |
| **OPEN BUG: white flashing + flashing water** | **Not fixed.** It came back with 1.4.2 (23:26 local), after TAA/reflection MSAA were reverted, so those were not the cause. The owner will hand it to another model; everything needed is in **`DLSS-FLASHING-HANDOFF.md`** (timeline, every DLSS hook with code references, logs, ranked hypotheses with tests). Owner's rule: DLSS stays on. |
| Incident: water glitching + white screen (1.4.0 runs, 2026-11-30 23:10-23:19 local) | The owner reported "the water is glitching like crazy" and a white screen. Logs showed nothing wrong: every feature Active, no ReShade errors. These were the **first launches where `taa = Off` and `reflectionMSAA = 1` were in effect** (1.3.0 wrote them at 22:58, the game reads system.xml at launch). Diff of system.xml against the pre-add-on backup: besides the max-profile water settings (unchanged since 1.0.0 runs, which had no complaint), the new values were taa High->Off, reflectionMSAA 0->1, sharpenIntensity 1->0, vSync 1->0, tripleBuffered true->false. Cause **not confirmed** (no one could test overnight). Most likely: `taa Off` while DLSS is on, a state the game's menu never produces (it greys TAA out under DLSS), which can break the temporal data RDR2's dithered water/hair rely on; second suspect reflection MSAA, which is applied to water reflections. **Fix in 1.4.1:** both made opt-in and reverted to the pre-add-on values (taa High, reflectionMSAA 0, which also meets "reflection MSAA 2x at most"). DLSS/DLAA stays the anti-aliasing. If the water is fine with 1.4.1, the owner can tick one risky option at a time in the overlay to find which one did it. If it still glitches, next suspects: the NVIDIA profile (G-SYNC windowed + forced V-Sync, also first active in these runs; untick ManageNvidiaAndRtss does not undo it, the profile must be reset in NVIDIA settings), then vSync/tripleBuffered |
| Third in-game run (1.3.0, 2026-11-30 22:58-23:06 local) | Owner approved the UAC prompt: RDR2MaxSetup set the 3 NVIDIA settings (were driver default); RTSS already had 120 FPS / passive wait (so the `PassiveWait` key exists in this RTSS). 6 settings reverted (dlssSharpen, vSync, tripleBuffered, taa, sharpenIntensity, reflectionMSAA 3->1). **Preset K verified: 6/6 hints read back** when the game created DLSS at 23:06, about 7 minutes after launch (DLSS is created when gameplay starts, not at the menu, so "Working" until then is normal) |
| Second in-game run (1.1.0, 2026-12-01 22:35 local) | Every feature Active. Rockstar overlay filter: 3 Social Club DLLs, 5 imports filtered, **1 Home press hidden through window messages** (the subclass route). Owner has not yet said whether the Rockstar overlay stayed closed |
| Rockstar launcher setting | Not changed. The launcher only shows its settings after sign-in, and the agent can't enter the owner's password. The addon filter replaces it |

### First in-game run (from ReShade.log and system.xml, 2026-12-01)

- ReShade 6.8.0.2155 loaded the add-on ("Registered add-on RDR2 Max ... API version 20").
- Black bars: both signatures found once (`letterbox enable` at RDR2.exe+0x320454, `letterbox alpha` at RDR2.exe+0x320545) and patched. **Signatures confirmed on this PC.**
- DLSS DLL: up to date (310.9.1.0).
- Max settings: backup made; 43 of 43 held, 19 changed (they apply from the next launch); file locked read-only. system.xml diff checked: only the intended values changed.
- DLAA: the export-table redirect caught `_nvngx.dll` loading (no "loaded before the addon" fallback line), the game's own call attached the hook on its main thread ("attached to an NGX parameter block"), then "output 3440x1440, game asked for 1147x480, rendering at native". **The DLAA override works.** A second query, output 3840x2160, also appeared (the game probes other sizes).
- The log ends at 22:09:27 local time with no shutdown lines, and the game was not running afterwards. Unknown whether the owner closed it or it crashed. The 1.1.0 status report's "Last updated" line will show how long the next run lasted.
- Not yet seen: the second launch with the max settings and DLSS-on in effect, and the overlay UI.

Things observed on the PC on 2026-12-01 before the first run:
- `ReShade.log` in the game folder was 0 bytes and `ReShade.ini` was 395 bytes. ReShade may not have run with the game yet, or it logs somewhere else. The Vulkan build of ReShade is installed as a Vulkan layer, so there is no `dxgi.dll` in the game folder, and the add-on search path is the game folder (`RDR2.exe`'s folder).
- `nvngx_dlss.dll` in the game folder is DLSS 310.9.1.0 (58,956,912 bytes). `nvngx_dlss.dll.dlsss` is DLSS Swapper's backup of the original.
- `system.xml` is format `<version value="37" />`, API Vulkan, DLSS off (`dlssIndex 0`) at the time it was read.
- GPU is an RTX 4090.

**What the next agent should do first:** read the results of the owner's
in-game test yourself. The owner does not want to copy them by hand. Read
these files from the game folder:
- `RDR2MaxStatus.txt` (this launch) and `RDR2MaxStatus.previous.txt` (the launch before), written by the addon (section 5.3),
- `ReShade.log` (ReShade's own log: its version, whether it loaded `RDR2Max.addon64`, and our `[RDR2 Max]` lines).

If `RDR2MaxStatus.txt` does not exist, the addon never started: check
`ReShade.log` for the ReShade version and an add-on load error. Then fix
whatever shows Failed or Attention (section 9 lists likely failures and the
fix for each one).

---

## 3. Where everything is

### Owner's PC (Windows)

| What | Path |
|---|---|
| Game folder (RDR2.exe, ReShade.ini, ReShade.log, nvngx_dlss.dll) | `J:\SteamLibrary\steamapps\common\Red Dead Redemption 2` |
| Installed addon | `J:\SteamLibrary\steamapps\common\Red Dead Redemption 2\RDR2Max.addon64` |
| This project's copy (source, docs, build) | `J:\SteamLibrary\steamapps\common\Red Dead Redemption 2\RDR2Max-project` |
| Setup helper the addon starts as administrator (6.7), and its log | `RDR2MaxSetup.exe`, `RDR2MaxSetup.log` in the game folder |
| Purge protection: guard (Steam launch option target), its log, the game-folder path it restores to, and the backup | `%LOCALAPPDATA%\RDR2Max\RDR2MaxGuard.exe`, `RDR2MaxGuard.log`, `game-folder.txt`, `files\` (C:\Users\Faaiz Rabbani\AppData\Local\RDR2Max) |
| Steam launch option to set once (by the owner, in Steam) | `"C:\Users\Faaiz Rabbani\AppData\Local\RDR2Max\RDR2MaxGuard.exe" %command%` |
| RTSS profile the helper writes | `C:\Program Files (x86)\RivaTuner Statistics Server\Profiles\RDR2.exe.cfg` (RTSS install path from `HKLM\SOFTWARE\WOW6432Node\Unwinder\RTSS\InstallPath`) |
| Folder the hidden ReShade effects are replaced by (empty; move an .fx in to use it) | `reshade-shaders\Shaders\Active` in the game folder |
| Status report the addon writes (this launch / launch before) | `RDR2MaxStatus.txt`, `RDR2MaxStatus.previous.txt` in the game folder |
| Profile the addon creates on first run | `J:\SteamLibrary\steamapps\common\Red Dead Redemption 2\RDR2MaxSettings.ini` |
| Addon options (written by the addon) | `ReShade.ini` in the game folder, section `[RDR2Max]` |
| Game settings file | `C:\Users\Faaiz Rabbani\Documents\Rockstar Games\Red Dead Redemption 2\Settings\system.xml` |
| Backup of the original settings (made on first change) | same folder, `system.xml.rdr2max-backup` |
| DLSS Swapper DLL cache | `C:\Users\Faaiz Rabbani\AppData\Local\DLSS Swapper\dlls\dlss\dlss_v<version>_<MD5>\nvngx_dlss.dll` |
| DLSS Swapper settings | `C:\Users\Faaiz Rabbani\AppData\Local\DLSS Swapper\json\settings.json` |
| Steam app id | 1174180 (`steam://rungameid/1174180`) |
| Game exe version | `RDR2.exe` 1.0.1491.50 |

### Cloud copies (only reachable from Claude sessions in this project)

- Shared project folder: `/mnt/project-files/rdr2-max-addon/` (source, docs, `build/RDR2Max.addon64`).
- Session working copy (gone when the session ends): `scratchpad/proj/`. The cross-compiled addon is `build-win/RDR2Max.addon64` there.

The PC copy and the shared project folder are the durable ones. Keep them identical.

---

## 4. Source layout

```
CMakeLists.txt                 build: rdr2max_core static lib, RDR2Max.addon64 + RDR2MaxSetup.exe (Windows), rdr2max_tests (Linux)
cmake/mingw-w64-x86_64.cmake   MinGW cross toolchain (x86_64-w64-mingw32-g++-posix)
cmake/mingw-compat/Windows.h   forwards <Windows.h> to <windows.h> for case-sensitive Linux
src/
  addon_main.cpp      ReShade entry points, options load/save, worker thread, the whole overlay UI
  options.hpp         Options struct (atomics) shared by all features, PreferredApi enum
  status.hpp/.cpp     per-feature status (State + message) for the UI; log() -> ReShade.log, ReShade adds the "[RDR2 Max] " prefix;
                      session log + build_report() for RDR2MaxStatus.txt
  win_util.hpp/.cpp   UTF-8/UTF-16, paths, known folders, read_file, write_file_atomic, read-only flag, FileStamp, get_proc<Fn>
  pattern.hpp/.cpp    byte-signature parser ("C6 05 ? ? ...") and matcher
  signatures.hpp      the black-bar signatures (the only game-specific bytes in the project)
  letterbox.hpp/.cpp  black bars: scan, verify, patch, re-assert, restore
  code_scan.hpp/.cpp  signature scan of the game's executable memory (shared by letterbox, cloth_rate, intro_skip)
  code_patch.hpp/.cpp  allocate a page near the game, atomic swap of a few code bytes (shared by cloth_rate, intro_skip)
  intro_skip_rules.hpp/.cpp  skip intro: signature, stub machine code, skip rules, startup window (portable, unit tested)
  intro_skip.hpp/.cpp   skip intro: find, verify the Bink import, install, hook, restore after startup
  cloth_patch.hpp/.cpp  60 Hz cloth: signature, cave machine code, atomic window, rate model (portable, unit tested)
  cloth_rate.hpp/.cpp   60 Hz cloth: find, allocate near, atomic install, live on/off byte, verify
  settings_xml.hpp/.cpp   surgical system.xml editing: find/apply/capture, profile parsing
  default_profile.hpp     built-in "max" profile (40 entries) + the owner's fixed rules (kDlssOnEntries, 12 entries)
  settings_enforcer.hpp/.cpp  applies the profile and API choice, watches the file, lock, backup, capture, restore
  dlss_versions.hpp/.cpp  parses DLSS Swapper folder names, compares versions
  dlss_installer.hpp/.cpp copies the newest verified DLSS into the game folder at startup
  pe_exports.hpp/.cpp     bounds-checked PE export- and import-table reader
  ngx_hook.hpp/.cpp       hooks NVIDIA's _nvngx.dll exports (EAT redirect) and the fallback path
  ngx_params.hpp/.cpp     NGX parameter-object vtable hook that forces DLAA
  rockstar_overlay.hpp/.cpp  hides the Home key from Rockstar's Social Club DLLs (import-table filters)
  nvidia_drs.hpp/.cpp     reads/writes RDR2's NVIDIA driver profile through NVAPI DRS (G-SYNC, driver V-Sync)
  rtss_cfg.hpp/.cpp       RTSS profile text: get/set "Key=Value" (platform independent, unit tested)
  rtss_profile.hpp/.cpp   finds RTSS, checks/writes Profiles\RDR2.exe.cfg (120 FPS, passive wait), asks RTSS to reload
  system_profiles.hpp/.cpp  add-on side: checks both at launch, starts RDR2MaxSetup.exe elevated when one is wrong
  file_guard.hpp/.cpp     the protected file list and the backup/restore copy (shared by the add-on and the guard)
  mod_backup.hpp/.cpp     add-on side of purge protection: refresh the backup, install the guard, report
  fullscreen.hpp/.cpp, fullscreen_recovery.hpp  restore fullscreen after Alt+Tab (1.4.5)
  quick_save.hpp/.cpp     Quick Saves controller: keys, auto timer, Script Hook script, copying, load/undo jobs (6.11)
  quick_save_ui.hpp/.cpp  the "Quick Saves" tab of the RDR2 Max window and its thumbnail textures
  save_library.hpp/.cpp   the Quick/Auto save library (portable, unit tested)
  save_slots.hpp/.cpp     putting a library save into a game slot safely: backup, verify, journal, undo (portable, unit tested)
  thumbnail.hpp/.cpp      screen capture -> 320x180 sRGB thumbnail, SDR/HDR10/scRGB (portable, unit tested)
  portable_file.hpp/.cpp  whole-file and atomic writes on std::filesystem paths, for the portable modules
  script_hook.hpp/.cpp    optional bridge to Script Hook RDR2 (exports resolved by name, nothing linked)
  reshade_abi.hpp         calls the few ReShade API virtual methods Quick Saves needs through their MSVC vtable slots
  hdr_mode.hpp/.cpp       Psycho V / game HDR: ReShade DisabledAddons and RenoDX tonemapper values (portable, unit tested)
  ccd_pick.hpp/.cpp       which CCD is the 3D V-Cache one (portable, unit tested) (1.5.9)
  cpu_affinity.hpp/.cpp   locks the game process to that CCD (1.5.9)
  display_hdr.hpp/.cpp    the game screen's HDR peak / full-frame / black level from DXGI (1.5.7)
  renodx_live.hpp/.cpp    finds RenoDX's running ShaderInjectData so the UI brightness slider is live (1.5.6)
  windows_hdr.hpp/.cpp    is Windows HDR on (display configuration API)
  ui_style.hpp            overlay colours shared by both tabs
  version.rc              version resource (shown by ReShade); numbers come from CMakeLists.txt project(VERSION)
tools/
  setup_main.cpp          RDR2MaxSetup.exe: writes the NVIDIA and RTSS profiles, logs to RDR2MaxSetup.log
  setup.rc, setup.manifest  its version resource and requireAdministrator manifest
  guard_main.cpp, guard.rc  RDR2MaxGuard.exe: Steam launch wrapper, restores missing files then runs %command%
  scripthook_asi.cpp, scripthook_rdr2.def  RDR2MaxScriptHook.asi: empty plugin that makes Script Hook's ASI loader load ScriptHookRDR2.dll at startup
tests/
  run_tests.sh            runs everything below; prints "ALL CHECKS PASSED"
  test_main.cpp           unit tests (Linux, no Windows needed)
  msvc_vtable_layout.cpp  NGX parameter class, compiled by clang with the MSVC ABI to confirm slot 12
  reshade_vtable_layout.cpp, msvc_stubs/  ReShade's own API headers compiled the same way, to confirm reshade_abi.hpp's slots
  data/system_v37.xml     a real v37 system.xml with personal values neutralised
  data/fake_nvngx.c       tiny DLL with NGX-named exports, for the export-table reader test
third_party/reshade/      ReShade 6.8.0 add-on SDK headers + LICENSE.md (BSD-3)
third_party/imgui/        Dear ImGui 1.92.5 headers (imgui.h, imconfig.h) + LICENSE.txt (MIT)
README.md, THIRD_PARTY_NOTICES.md, HANDOFF.md
```

About 3,500 lines in total. Every source file starts with a comment that
explains why it exists and the non-obvious decisions in it. Read those
comments; they are part of the documentation.

---

## 5. Architecture

### 5.1 Load and lifetime

1. ReShade loads add-ons from the game folder when the game creates its
   Vulkan device (or D3D12 device), and unloads them when the device is
   destroyed. RDR2 can recreate its device (resolution or API changes).
2. `AddonInit` calls `reshade::register_addon`, then `register_overlay("RDR2 Max", ...)`, then `start_core()` through `std::call_once`.
3. `start_core()` runs once per process, in this order (the order matters):
   0. Start the status report (`RDR2MaxStatus.txt`).
   1. **Pin the module** with `GetModuleHandleExW(... PIN ...)`. Game code and
      NVIDIA's export table end up pointing into our DLL, so it must never be
      unloaded, even when ReShade unloads add-ons.
   2. `rockstar_overlay::start()`: resolves the real user32 functions, registers a loader notification for Social Club DLLs and filters any already loaded.
   3. `ngx_hook::start()`: registers a loader notification for `_nvngx.dll` before anything can load it.
   4. `dlss_installer::run_at_startup()`: copies the new DLSS DLL before the game loads `nvngx_dlss.dll`.
   5. `settings::start()`: records which API the game launched with, loads the profile, first apply.
   6. Starts the worker thread.
4. `AddonUninit` unregisters the overlay and the add-on and clears the log
   sink. The worker keeps running (the module is pinned), which is intended.

### 5.2 Worker thread

`worker_main` in `addon_main.cpp` loops every 250 ms:

```
ngx::set_force_dlaa(option)   // pass the UI toggle to the hook
letterbox::tick()             // scan every 2 s until found (max 10 min), then verify every 1 s
settings::tick()              // handle UI requests; re-apply when system.xml changes and has settled for 1 s
dlss_installer::tick()        // only acts on the "Install now" button
ngx_hook::tick()              // fallback path only, plus status text
rockstar_overlay::tick()      // every 2 s: find Social Club DLLs, (re)apply import filters; status with block counts
write_report_if_changed()     // RDR2MaxStatus.txt
```

Each tick function throttles itself. The UI never does work itself. It sets
an option or a request flag (`request_apply`, `request_capture`,
`request_restore_backup`, `request_install_now`), and the worker picks it up.

### 5.3 Status and logging

Each feature has a row in `status.cpp`: a `State` (Off, Working, Ok, Warning,
Error) and a message. The overlay shows them as coloured badges: Off grey,
Working amber, Active green, Attention orange, Failed red. Important events
also go to `ReShade.log` through `log()`; ReShade puts `[RDR2 Max] ` in front of each line.

**Status report file.** `status.cpp` also keeps the last 400 log messages of
the session (with local times) and a revision counter. The worker
(`write_report_if_changed` in `addon_main.cpp`) writes
`RDR2MaxStatus.txt` next to `RDR2.exe` atomically: within a second of any
change, and every 10 seconds regardless. At startup the previous file is
renamed to `RDR2MaxStatus.previous.txt`. Layout:

```
RDR2 Max 1.0.0 status report
Session started / Last updated / Game (path + exe version) / Running API, next launch / Settings file / Options
== Features
Black bars: Active - <message>        (one line per feature: Active, Working, Attention, Failed or Off)
...
== Log (this session, oldest first)
HH:MM:SS INFO  <message>
```

**When debugging, read this file first, then `ReShade.log`.** If the game
crashed, the report shows how far it got.

### 5.4 ABI rule (do not break this)

The addon is built with MinGW, but ReShade is built with MSVC. That works
because `addon_main.cpp` is the only file that includes `reshade.hpp`, and it
only uses:
- ReShade's exported C functions (register_addon, register_overlay, config get/set, log), and
- the ImGui function table that ReShade passes in (plain function pointers).

It never calls a virtual method on a ReShade API object (`reshade::api::*`)
directly, and it never calls ImGui functions that return `ImVec2`/`ImVec4` by
value, because MSVC and MinGW return those differently. The one exception
(1.5.0) is `src/reshade_abi.hpp`: Quick Saves needs `effect_runtime`'s screen
capture and `device`'s texture functions, so it reads them from their vtable
slots and calls them with MSVC's member-function convention (`this` first,
struct results through a pointer passed second). `tests/run_tests.sh`
compiles ReShade's own headers with clang in MSVC mode and fails if any slot
number in `reshade_abi.hpp` is wrong. Add new calls only that way, with a
slot check. `ImTextureID` is defined as
`ImU64` before `imgui.h`, which the SDK requires. If you need a ReShade API
object's methods, build with MSVC instead (CMake supports it, see section 7).

The SDK headers are ReShade **6.8.0**, API version 20, and they need ImGui
**1.92.5** (`IMGUI_VERSION_NUM 19250`). A ReShade older than 6.8.0 will
refuse to load the addon. If ReShade releases a newer SDK, the old addon
normally keeps working. Only update `third_party/` if a new ReShade refuses
it, and then update both the ReShade and ImGui headers together.

---

## 6. Each feature in detail

### 6.1 Cutscene black bars (`letterbox.cpp`, `signatures.hpp`, `pattern.cpp`)

**What the game does:** RDR2 renders the full image and draws the bars on
top. Two one-byte immediates in its code decide whether they are drawn:

| Name | Signature | Immediate offset | Original | Patched |
|---|---|---|---|---|
| letterbox enable | `C6 05 ? ? ? ? 01 77 07 40 88 3D ? ? ? ?` | 6 | `01` | `00` |
| letterbox alpha | `C6 05 ? ? ? ? FF 0F 28 74 24 60` | 6 | `FF` | `00` |

`C6 05 rel32 imm8` is `mov byte ptr [rip+rel32], imm8`. Setting the immediate
to 0 means the game stores 0 (bars off / fully transparent).

Sources: RDR2FullFrame by hungr1yuri (first signature) and
rdr2-ultrawide-proper-black-bar-fix by rschi (second). Both MIT, both
confirmed by their authors on RDR2 1.0.1491.50, which is the version on the
owner's PC.

**How the addon applies it:**
1. Refuses to run unless the host exe is `RDR2.exe`.
2. Every 2 s, scans the executable sections of RDR2.exe in memory. It reads
   with `ReadProcessMemory` on its own process, so a page that can't be read
   is skipped instead of crashing. **Why retry:** RDR2 is protected by Arxan,
   which decrypts code while the game loads, so the bytes are not there at
   first. The addon gives up after 10 minutes and reports Failed.
3. A signature must match **exactly once**. Zero or more than one match â†’ no patch, Failed.
4. The byte at the patch site must be the expected original (or already 0).
   Anything else â†’ no patch, Failed.
5. Writes with `VirtualProtect` + `FlushInstructionCache`, then restores the old protection.
6. Every second it checks the byte again and re-patches if something restored
   it (it counts these in `restores_seen`). Unticking the option writes the
   original byte back.

**If a game update breaks it:** the overlay says the signature was not found.
Find the new instruction (Cheat Engine or x64dbg, or the upstream projects
above, which may have updated signatures), and update `signatures.hpp`. Never
replace it with an offset.

**Ultrawide note:** removing the bars shows the full rendered frame, so
cutscenes look a little wider than the director framed them. All bar-removal
mods do this.

### 6.2 Max settings (`settings_enforcer.cpp`, `settings_xml.cpp`, `default_profile.hpp`)

**Why the game resets settings:** RDR2 rewrites `system.xml` (for example
after a driver change, crash or hardware check) and can fall back to lower
values. The addon re-applies its values and can lock the file read-only.

**Profile:** `RDR2MaxSettings.ini` in the game folder, one `name = value` per
line, `;` comments. The addon writes it from `default_profile.hpp` on first
run. From then on the file is the source of truth. `parse_profile` rejects
unsafe names/values (anything that could break the XML) and rejects `API` (the
API has its own option).

Built-in profile (40 entries): every quality option at `kSettingLevel_Ultra`
except `furDisplayQuality` (High is its top level),
`anisotropicFiltering = 4` (16x), `waterSimulationQuality = 4`,
`lodScale = 1.0`, `grassLod = 3.0`, tree tessellation, full-screen SSAO,
unclamped volumetric raymarch resolution, long shadows, particle shadows, etc.
It does **not** touch resolution, HDR, refresh rate, motion blur or
resolution scale.

**Fixed rules (`fixed_rules()` = `kDlssOnEntries` + TAA + reflection MSAA + screen type, 13 entries by default, the owner's rules):** `windowed 0` (exclusive fullscreen, only while `ForceExclusiveFullscreen` is on), `msaa 0` and `fxaaEnabled false` (base MSAA and FXAA off), `dlssIndex 2`,
`dlssQuality 2` (DLSS on, Quality), `dlssSharpen 0`, `fsr2Index 0`, `vSync 0`,
`tripleBuffered false`, `ReflexSettings kSettingReflex_Off`,
`sharpenIntensity 0` (TAA sharpening), then `taa kSettingLevel_High` and
`reflectionMSAA 0` (off) by default, or `taa kSettingLevel_Off` / `reflectionMSAA 1` (2x)
when `ForceTaaOff` / `ReflectionMSAA2x` are on. Those two were always-on in
1.3.0/1.4.0 and became opt-in in 1.4.1 after the water / white-screen report
(section 2). They are
written whenever KeepMaxSettings is on, and `settings_xml::merge_fixed` drops
any profile line with the same name, so an old or edited `RDR2MaxSettings.ini`
(or "Capture") can't undo them; such lines are logged once as ignored.
`ssdoTAABlendEnabled` is left alone on purpose: it is the ambient-occlusion
temporal blend, not anti-aliasing.

**Self-healing log:** every value the add-on puts back is logged as
`Max settings: reverted <name>: <old> -> <new>`, in ReShade.log and RDR2MaxStatus.txt.

**How applying works (`apply()`):**
1. Reads system.xml (max 1 MB). It must contain
   `<rage__fwuiSystemSettingsCollection>`, or nothing is touched.
2. For each wanted entry, `settings_xml::find` locates the element by exact
   name. RDR2 uses two shapes, `<name>text</name>` and `<name value="x" />`.
   The shape is taken from the file and kept. Missing / Ambiguous / Malformed
   entries are **skipped and logged**, never added.
3. Only the value bytes change. Every other byte of the file, including
   formatting and other settings, stays identical (tested).
4. The fixed rules above are part of the wanted entries (always, while KeepMaxSettings is on).
5. If PreferredAPI is not `unchanged`, it sets `<API>` (see 6.3).
6. If anything changed: first-ever change makes a one-time backup
   `system.xml.rdr2max-backup` (if the backup fails, it does not write). Then it
   writes through a temporary file and `MoveFileEx` replace (atomic), and sets
   read-only if the lock is on.
7. Lock = `LockSettingsFile && KeepMaxSettings`. When nothing changed it still
   sets or clears the read-only flag to match.

**Watching:** `tick()` compares the file's stamp (size + write time). When it
changes, it waits until it has been stable for 1 s (so it doesn't fight the
game mid-write), then calls `apply()` again.

**Timing caveat:** the game reads system.xml before ReShade loads the addon.
Changes made at launch take effect at the **next** launch. That is why the
README says to restart once.

**UI actions:** Apply now; Capture my in-game settings (reads the current
system.xml values of every profile entry and rewrites `RDR2MaxSettings.ini`);
Restore original (turns KeepMaxSettings off, saves the option, writes the
backup back, unlocked).

### 6.3 Vulkan / DirectX 12

- Option `PreferredAPI` = `vulkan`, `dx12` or `unchanged` (default).
- It is written to `<API>` in system.xml as `kSettingAPI_Vulkan` or `kSettingAPI_DX12`, and enforced like the max settings.
- `launch_api()` is what system.xml said when the addon started (what is running now). `configured_api()` is what it says now (next launch). The overlay shows both.
- ReShade has separate builds per API. If the owner switches to DX12, ReShade must also be installed for DX12 (the installer's DirectX 10/11/12 option puts `dxgi.dll` in the game folder). Then the addon loads in both. Vulkan ReShade works as a layer.

### 6.4 Newest DLSS from DLSS Swapper (`dlss_installer.cpp`, `dlss_versions.cpp`)

1. Cache folder: `DlssSwapperDllDir` option, or `%LOCALAPPDATA%\DLSS Swapper\dlls\dlss`.
2. Each subfolder `dlss_v<a.b.c.d>_<MD5>` is parsed. The newest version by number wins (not by string).
3. Compares with the file version of the game's `nvngx_dlss.dll`. Same or newer â†’ "up to date".
4. If DLSS is already loaded in the process (`GetModuleHandleW("nvngx_dlss.dll")`), it does not replace it and says it will install on the next launch.
5. Checks before installing (any failure â†’ Failed, nothing changed):
   - MD5 of the cached file (BCrypt) equals the MD5 in the folder name,
   - the file has a valid Authenticode signature (`WinVerifyTrust`),
   - the file's version equals the folder's version.
6. Backup: if neither `nvngx_dlss.dll.dlsss` (DLSS Swapper's) nor `nvngx_dlss.dll.rdr2max-backup` exists, copy the current DLL to `.rdr2max-backup`.
7. Copies to a temporary file next to the target, then replaces atomically.
8. It runs synchronously in `AddonInit` (before the game loads DLSS). The "Install now" button runs it again from the worker.

On the owner's PC the game already has 310.9.1.0, the newest in the cache, so the expected status is "up to date".

### 6.5 Force DLAA (`ngx_hook.cpp`, `ngx_params.cpp`, `pe_exports.cpp`)

**Idea (same as DLSSTweaks' ForceDLAA):** when the game asks NVIDIA's NGX for
the optimal render size for DLSS, answer with the full output size. DLSS then
renders at 1.0 scale, which is DLAA.

**How:**
1. `LdrRegisterDllNotification` (from ntdll) calls us when `_nvngx.dll` (the
   driver's NGX core) loads.
2. We redirect 9 entries in `_nvngx.dll`'s **export address table**:
   `NVSDK_NGX_{VULKAN,D3D12,D3D11}_{GetCapabilityParameters,AllocateParameters,GetParameters}`.
   An EAT entry is a 32-bit RVA, so it can't point straight at our DLL. We
   allocate a page within 4 GB above `_nvngx.dll`'s image and put 16-byte stubs
   there (`FF 25 00000000` + 8-byte absolute address) that jump to our
   wrappers. Forwarded exports are skipped. `pe_exports.cpp` reads the export
   table with bounds checks.
3. Each wrapper calls the original. When it returns a parameter object, we
   patch **vtable slot 12** of that object's class. Slot 12 is
   `Get(const char*, unsigned int*)`. MSVC orders overloads in reverse
   declaration order; this was confirmed by compiling the class with clang's
   MSVC ABI (`tests/msvc_vtable_layout.cpp`) and matches DLSSTweaks. Up to 8
   distinct vtables are remembered so each is patched once.
4. Our `Get` calls the original, then, when Force DLAA is on, replaces the
   value for `OutWidth`, `DLSS.Get.Dynamic.Max.Render.Width` and
   `DLSS.Get.Dynamic.Min.Render.Width` with `Width` (and the same for Height).
   Only when: the original call succeeded, the value is non-zero, it is â‰¤ the
   output size, and the output is â‰¤ 16384. Otherwise it leaves the value alone.
5. **Fallback:** if `_nvngx.dll` was already loaded before the addon (its
   exports already resolved by the game), the addon calls
   `AllocateParameters`/`DestroyParameters` every 2 s for 5 minutes to get a
   parameter object and patch the shared vtable. If that never works, the
   overlay says to restart the game.
6. Force DLAA also turns DLSS on in system.xml (6.2 step 4), because DLAA
   needs DLSS active. Like every system.xml change, it takes effect from the
   next launch.

The UI shows the last output size and what the game asked for, e.g. "output
3440x1440, game asked for 2293x960, rendering at native".

---

### 6.5b DLSS preset K (`ngx_hook.cpp`, `ngx_params.cpp`)

Besides the 9 parameter exports, `redirect_exports` also redirects
`NVSDK_NGX_VULKAN_CreateFeature`, `NVSDK_NGX_VULKAN_CreateFeature1`,
`NVSDK_NGX_D3D12_CreateFeature` and `NVSDK_NGX_D3D11_CreateFeature` (13 stubs in
total). When the game creates feature 1 (`NVSDK_NGX_Feature_SuperSampling`),
`ngx::apply_preset` calls the parameter block's `Set(const char*, unsigned int)`
(**vtable slot 4**, checked with clang's MSVC ABI in `run_tests.sh`, like slot 12)
for `DLSS.Hint.Render.Preset.{DLAA,Quality,Balanced,Performance,UltraPerformance,UltraQuality}`,
then reads each back with Get. The original CreateFeature runs after that, so
DLSS uses the preset. Values (nvsdk_ngx_defs.h, SDK 310): default 0, A-F 1-6,
G 7, H/I reserved, J 10, **K 11**. Option `DLSSPreset` (default K, `game` = off).
Status row "DLSS preset": Active only when all 6 hints read back.
Limit: in fallback mode (NGX loaded before the addon), CreateFeature is not
hooked, so the preset needs a restart. Preset K needs DLSS 310+.

### 6.6 Rockstar overlay off (`rockstar_overlay.cpp`, `pe_exports.cpp`)

**Problem:** Rockstar's Social Club overlay (loaded into the game from
`C:\Program Files\Rockstar Games\Social Club\`) opens on Home, which is
also ReShade's overlay key (`KeyOverlay=36` in ReShade.ini). Rockstar has no
way to remove its key, and the launcher's settings need a signed-in session.

**How:** the addon changes the **import address table** of every module whose
path contains `\Social Club\` (and no other module), so these calls go to
filters in our DLL:

| Import | Filter |
|---|---|
| `GetAsyncKeyState`, `GetKeyState` | return 0 for VK_HOME |
| `GetKeyboardState` | clears the VK_HOME byte |
| `GetRawInputData` | turns a VK_HOME keyboard packet into VKey 0xFF in Social Club's copy only |
| `SetWindowLongPtrA/W` (GWLP_WNDPROC) | puts a slot procedure in front of Social Club's window procedure. Home key messages skip Social Club and go to the procedure it replaced (the game's). When Social Club restores the old procedure, the slot is released |
| `SetWindowsHookExA/W` (WH_KEYBOARD, WH_KEYBOARD_LL, WH_GETMESSAGE, WH_CALLWNDPROC, WH_CALLWNDPROCRET, only hooks that run in this process) | slot hook procedure that skips Social Club's procedure for Home and calls `CallNextHookEx` |
| `GetProcAddress` (kernel32 and the libraryloader API sets) | returns the filters above when Social Club looks up those user32 functions at run time |

Timing: a loader notification filters a Social Club DLL the moment it loads,
before its startup code runs. The worker re-applies every 2 s, using a
toolhelp module snapshot and holding a module reference while patching, in
case the loader rewrote the table. The real functions are resolved with
`GetProcAddress(user32)` before anything is patched. If any of them is
missing, nothing is patched.

**What the status line tells you:** the number of Social Club DLLs and of
filtered imports found, and how many Home *presses* each route hid (key
state, raw input, window messages, hooks). Polling while Home is up is not
counted. After a test in which Home was pressed:
- overlay did not open, and one counter > 0: working. The counter shows the route Social Club uses.
- overlay opened, all counters 0: Social Club gets keys another way. Candidates: `SetWindowSubclass` (comctl32), DirectInput, or the game passing window messages to Social Club through its SDK. Add a filter for that route.
- "reads the keyboard some other way": none of the listed imports exist in Social Club's DLLs.

**In the game (2026-12-01, 1.1.0):** 3 DLLs (SocialClubVulkanLayer.dll,
socialclub.dll, discord_partner_sdk.dll), 5 imports filtered, 1 Home press
hidden through window messages. The owner has not confirmed the visual result yet.

### 6.7 G-SYNC, driver V-Sync and the RTSS 120 FPS cap (`nvidia_drs.cpp`, `rtss_profile.cpp`, `rtss_cfg.cpp`, `system_profiles.cpp`, `tools/setup_main.cpp`)

**What is wanted (owner's rules):** NVIDIA profile of RDR2.exe:
`VSYNCMODE_ID 0x00A879CF = VSYNCMODE_FORCEON 0x47814940` (driver V-Sync; in-game
V-Sync is forced off by 6.2), `VRR_APP_OVERRIDE_ID 0x10A879CF = ALLOW 0`
(G-SYNC allowed for the app), `VRR_MODE_ID 0x1194F158 = FULLSCREEN_AND_WINDOWED 2`
(the game runs borderless, `windowed value=2`). RTSS profile of RDR2.exe:
`Limit=120`, `LimitDenominator=1`, `PassiveWait=1`.

**Vulkan present method (1.5.4):** `OGL_CPL_PREFER_DXPRESENT_ID 0x20D690F8 =
PREFER_ENABLED 1` ("Prefer layered on DXGI Swapchain"; driver default is Auto, 2).
Why: the owner reported that after Alt+Tab the HDR picture comes back desaturated.
ReShade.log of 2026-12-01 14:20-15:34 shows RDR2 created its swapchain 4 times, all
during startup (RenoDX upgrades each to r10g10b10a2 + hdr10_st2084), and never during
the later Alt+Tabs, and the fullscreen recovery logged nothing because the game's
request and window stayed the same. So the game and RenoDX keep HDR10; what changes
is how NVIDIA's driver presents a native Vulkan swapchain once fullscreen ownership
was lost. Layered on DXGI makes the driver present through a DXGI flip-model
swapchain, which Windows keeps in HDR across focus changes and promotes to
independent flip in fullscreen (G-SYNC still applies). This is the setting players
report fixes RDR2 Vulkan HDR after Alt+Tab (steamcommunity.com/app/1174180/discussions/0/3770110414849231387).
The game's own Screen Type stays Fullscreen (`windowed 0`). Not yet confirmed on the
owner's PC: if the picture is still washed out after Alt+Tab, search RDR2MaxStatus.txt
for "Fullscreen:" and "NVIDIA profile:" and check that the profile line names the
present method; the driver applies it from the next launch after RDR2MaxSetup.exe
wrote it (one UAC prompt).

**Sources:** IDs and values from NVIDIA's `NvApiDriverSettings.h`; NVAPI
function IDs from `nvapi_interface.h`; struct layouts (`NVDRS_SETTING_V1`, 12320
bytes under `#pragma pack(4)`; `NVDRS_APPLICATION_V1`, 12296 bytes), status codes
(-137 INVALID_USER_PRIVILEGE, -160 SETTING_NOT_FOUND, -163/-166 not found) and
`NVDRS_DWORD_TYPE = 0` from `nvapi.h` / `nvapi_lite_common.h`
(github.com/NVIDIA/nvapi, checked 2026-12-01; `static_assert`s keep the sizes).
RTSS: `Limit=`/`LimitDenominator=` keys, the `Profiles\<exe>.cfg` / `Profiles\Global`
files, the registry key and `RTSSHooks64.dll!UpdateProfiles` are taken from
DynamicFPSLimiter's `rtss_functions.py`. **`PassiveWait` is not documented by
RTSS**; the code only writes it when RTSS's own `Profiles\Global` contains that
key (so the installed RTSS knows it). If it does not, the status says so.

**Flow:**
1. The worker calls `system_profiles::tick()`. At launch and every 60 s it
   checks both profiles **read-only**: NVAPI DRS `FindApplicationByName` (full
   exe path first, as NVIDIA recommends, then the bare name) + `GetSetting`, and
   reading the RTSS .cfg file. Each differing value is logged as
   `NVIDIA profile: <setting>: <old> -> <wanted>` / `RTSS profile: <key>: <old> -> <wanted>`.
2. Writing needs administrator rights (NVIDIA's DRS database and RTSS in
   Program Files). When something is wrong, the add-on starts
   `RDR2MaxSetup.exe` from the game folder with `ShellExecuteEx("runas")` on
   its own thread (the UAC prompt blocks that call). Automatic at most once
   per launch, so a declined prompt is not repeated; the overlay's "Fix now"
   runs it again.
3. The helper (`requireAdministrator` manifest, no window) writes the NVIDIA
   settings and `SaveSettings`, writes the RTSS .cfg atomically (new file = a
   copy of `Global`, as RTSS does) and calls `UpdateProfiles` so the running
   RTSS reloads it. It writes `RDR2MaxSetup.log`; the add-on copies those lines
   into its log (`Setup: ...`) and re-checks.
4. Status rows "NVIDIA profile" and "RTSS FPS cap" (overlay section
   "G-SYNC, V-Sync and frame cap", summary rows "G-SYNC + driver V-Sync",
   "RTSS 120 FPS cap"). RTSS installed but not running = Attention.

**Limits:** driver profile changes apply from the next game launch. The
global "Enable G-SYNC" tick box in the NVIDIA Control Panel (per monitor) is
not a profile setting, so it is not touched; if G-SYNC is off there, nothing
here turns it on. Not run on the PC yet: the NVAPI calls, the UAC flow and the
RTSS write are only compile-tested.

### 6.8 Stock ReShade effects hidden (`addon_main.cpp: hide_stock_effects`)

ReShade's installer sets `[GENERAL] EffectSearchPaths=.\reshade-shaders\Shaders\**`,
so every downloaded effect is listed. At `AddonInit`, if the value is exactly
that default (and `HideStockEffects` is on), the add-on creates
`reshade-shaders\Shaders\Active` and sets the path to `.\reshade-shaders\Shaders\Active\**`
through ReShade's config API. Nothing is deleted. To use an effect again, copy its `.fx` into `Active` with `ReShade.fxh` and `ReShadeUI.fxh` (the include search uses the effect paths). The add-on also wrote `Active\README.txt` with these steps on 2026-12-01. A path set by hand is never
changed; re-running the ReShade installer resets it and the add-on fixes it
again at the next launch. On 2026-12-01 the same change was also made directly
in the PC's ReShade.ini.

### 6.9 DLAA / DLSS Quality switch

`ForceDLAA` is shown as two radio buttons. DLAA = the NGX output-size override
(6.5); DLSS Quality = no override, so DLSS renders at the game's Quality
resolution (dlssQuality 2 is always written, 6.2). The NGX hook reads the
option every frame, but DLSS only takes a new render size when the game
creates the DLSS feature again (launch, resolution or DLSS change in the
menu), so the switch applies then. The status row says which mode is active.

### 6.10 Purge protection (`file_guard.cpp`, `mod_backup.cpp`, `tools/guard_main.cpp`)

**Problem (owner, 2026-12-01):** the Rockstar launcher periodically deletes
files it doesn't know from the game folder, which would remove the add-on
and ReShade's files.

**Design:** the backup lives outside the game folder, in
`%LOCALAPPDATA%\RDR2Max\files`. Protected (relative to the game folder):
`RDR2Max.addon64`, `RDR2MaxSetup.exe`, `RDR2MaxGuard.exe`, `RDR2MaxSettings.ini`,
`ReShade.ini`, `ReShadePreset.ini`, `dxgi.dll` (only if present, i.e. DX12
ReShade), `nvngx_dlss.dll`, and the `reshade-shaders` folder (recursive, no
reparse points, depth 16). The Vulkan ReShade itself is a layer in
`C:\ProgramData\ReShade`, outside the game folder, so not at risk.

1. **Add-on, once per launch** (worker, after the DLSS install): writes
   `game-folder.txt`, copies `RDR2MaxGuard.exe` to `%LOCALAPPDATA%\RDR2Max`
   (skipped silently while it is running), and mirrors the protected files to
   `files\` (copy when missing or size/write time differ; temp file + replace).
2. **Guard** = Steam launch option `"<LOCALAPPDATA>\RDR2Max\RDR2MaxGuard.exe" %command%`.
   It reads `game-folder.txt` (fallback: folder of the first token of
   %command%), copies back every backed-up file that is **missing** (never
   overwrites), writes `RDR2MaxGuard.log`, sets `RDR2MAX_GUARD=1`, runs the rest
   of its own raw command line unchanged with `CreateProcessW` and waits for
   it (Steam keeps showing the game as running). It never blocks the launch.
3. **Status row "Purge protection":** Active when the game came through the
   guard (env var, or a guard log less than 15 min old, because an already
   running Rockstar launcher may start RDR2.exe without the guard's
   environment). Otherwise Attention with the launch option text; the
   overlay has a "Copy launch option" button.

**Limits:** the owner sets the Steam launch option by hand (once, after the
first launch with 1.4.0, because the guard is installed by that launch).
If the Rockstar launcher deletes files *after* the guard ran and before the
game loads ReShade, nothing restores them that launch. Compile-tested only.

### 6.11 Quick Saves (`quick_save*.cpp`, `save_library.cpp`, `save_slots.cpp`, `thumbnail.cpp`, `script_hook.cpp`, `reshade_abi.hpp`)

The owner's request (2026-12-01): port their Death Stranding "Director's Cut QuickSaves" mod (`J:\SteamLibrary\steamapps\common\DEATH STRANDING DIRECTORS CUT`, a ReShade add-on, DirectorCutQuickSaves 0.2.6) "with the same functionality and intent, nothing redundant", as a separate overlay tab, and **everything from the ReShade overlay, nothing through RDR2's own menus**. What was ported:

| Death Stranding mod | RDR2 Max |
|---|---|
| F5 Quick Save, up to 3 independent keys, "Reset to F5" | Same. Keys `QuickSaveKey1..3` (virtual-key codes), assigned by clicking and pressing a key in the tab. Keys are ignored while the ReShade overlay is open or the game isn't focused |
| Thumbnail = the moment the key was pressed | Same: `reshade_present` captures the back buffer on the key press frame (one-frame hitch, like a ReShade screenshot) and `thumbnail.cpp` makes a 320x180 sRGB picture. HDR10 (PQ, BT.2020) and scRGB are tone mapped so HDR thumbnails don't look washed out |
| No saves in cutscenes or world transitions | Script Hook check before every save: Red Dead Online, loading screen, faded screen, pause menu, player dead/not playing, player control off (cutscenes), mission in progress, wanted/being arrested, in combat. A Quick Save is refused with the reason; an Auto Save waits until it's allowed |
| Auto Save, off by default, 1-60 minutes, "Next save in m:ss" | Same (`AutoSave`, `AutoSaveMinutes`, default 10). Any save restarts the countdown |
| Quick and Auto lists with thumbnails, Keep last 1-100 (Quick 100, Auto 15), lowering asks first | Same (`KeepQuickSaves`, `KeepAutoSaves`) |
| Load from the list, with a confirmation | Load puts the save into one of the game's slots as the most recent save (below) |
| DS-only extras (vehicles, Sam turning, repair, ultrawide, DLAA/preset K) | Not ported: DS-specific or already in RDR2 Max |

How a save is made: the game writes it. Script Hook RDR2 (`ScriptHookRDR2.dll` from dev-c.com, in the game folder) runs `script_main()` on the game's script thread; it calls the game's own `SAVEGAME_SAVE_SP` with `SAVEGAMETYPE_SP_AUTOSAVE` (the silent checkpoint save, so no game menu opens), waits for `SAVEGAME_IS_SAVE_PENDING`, checks `_SAVEGAME_HAS_SAVE_FAILED`. Native hashes are from alloc8or's rdr3-nativedb and don't change between game updates. The worker then finds the slot file the game just wrote in `Documents\Rockstar Games\Red Dead Redemption 2\Profiles\<id>\SRDR300NN` (newest file written after the save started, settled for 0.5 s), and copies it into the library. Without Script Hook, the add-on loads normally and the tab says saving is off; loading still works.

Where the tab lives (1.5.2): the "RDR2 Max" overlay window has its own tab bar, "Settings" and "Quick Saves" (`draw_overlay` in `addon_main.cpp`). 1.5.0 registered Quick Saves as a second `register_overlay` window, but ReShade only docks add-on windows into its main tab bar when it builds a fresh layout (`runtime_gui.cpp`, `init_window_layout`); with the owner's saved layout the window was not a tab and the owner could not find it. Don't go back to a second overlay window.

Save toast (1.5.4): the owner asked why there was no on-screen notice when a save happens, as in the Death Stranding mod. The 1.5.0 port copied the DS tab's status line ("Saved: ...") but missed that the DS mod also draws a separate small window, `##DSDCQuickSaveNotice`, on top of the game while the overlay is closed. RDR2 Max now does the same: `quick_save::notice()` holds the latest attempt (Saving / Saved / Not saved, headline and detail, set in `quick_save.cpp` at every start, success and refusal), and `quick_save_ui::draw_toast` draws it top-centre on `addon_event::reshade_overlay`, which ReShade calls every frame inside its ImGui frame even with the overlay closed. "Saving..." (amber) stays until the result replaces it (75 s cap); "Quick Save saved" / "Auto Save saved" (green, with the save's title) stays 4 s; "... not made" (red, with the reason) 6 s; each fades out over 0.6 s. The window takes no input or focus.

Whole-second save stamps (1.5.4): RDR2 writes its slot files with whole-second modification times (`SRDR30015` shows ...000 ms, its `.bak` does not). 1.5.3 accepted a slot file as the new save only when its time was at or after the moment the save started, so a save that finished in the second it started was ignored and reported as "the game saved, but no new save file appeared" (every other Auto Save on 2026-12-01: 14:46, 15:06). `save_slots::is_new_save` now takes the newest slot file from just before the save and accepts a file that differs from it and is at most 2 s older than the start. Unit-tested in `test_save_slots`.

Loading Script Hook (1.5.3): the game must load `ScriptHookRDR2.dll` at startup, like every Script Hook mod. Script Hook's ASI loader (`dinput8.dll` from the same zip) loads every `*.asi` in the game folder when the game starts, and `RDR2MaxScriptHook.asi` (`tools/scripthook_asi.cpp`, built from `tools/scripthook_rdr2.def` with dlltool) imports one Script Hook function, so Windows loads `ScriptHookRDR2.dll` with it. The add-on never loads Script Hook itself: 1.5.1 did, with LoadLibrary from the worker thread once the game was running, and the game froze at startup on 2026-12-01 (ReShade.log stopped 1 s after launch, ScriptHookRDR2.log stopped at "INIT: Started", no RDR2MaxStatus.txt was written). Don't bring that back. The worker only looks for the loaded module and registers the Quick Saves script (`script_hook.cpp`). Script Hook closes the game if you go into Red Dead Online. All three files are in the purge guard's protected list.

Library: `%USERPROFILE%\Saved Games\RDR2Max QuickSaves\{quick,auto}\<id>\save.dat, thumb.raw, entry.ini`. Entries are staged and renamed into place; each records the save's size and FNV-1a checksum and is verified before use.

**Loading, and why there is no direct load.** RDR2 has no script function that loads a save (none in the native database; the closest, `_QUEUE_SAVEGAME_OPERATION`, is undocumented), and RAGE Plugin Hook's documentation says plugins that load saves crash the game. Loading directly would need reverse-engineering the Arxan-protected `RDR2.exe`, which can't be done safely or update-proof. So the owner's "experimental direct load" was **not** shipped as a switch that does nothing. What Load does instead (`save_slots.cpp`, the owner's "make it safe" rule): validate the save; pick an empty manual slot (14 down to 0), or the slot it filled last time if untouched, or the oldest manual slot; back up that slot's file and `.bak` to `<library>\slot-backups\<time>-slotNN` and check the copies byte for byte; write `slot-journal.ini`; write the slot atomically and read it back. The autosave slot (15) is never written. Undo puts back exactly what was there (or empties the slot), and refuses if the game has saved into that slot since. The placed save is the newest file, so it is the one Story mode continues from.

Script Hook restarts script functions when the game reloads; a save cut short that way is cleared on restart, and a 72 s watchdog on the worker frees Load/Undo if the script never comes back.

### 6.12 HDR mode: Psycho V or the game's own HDR (`hdr_mode.cpp`, `addon_main.cpp: apply_hdr_mode`, `windows_hdr.cpp`)

Owner's request (2026-12-01): "implement the Psycho V thing as a toggle, defaulted to on, and ensure HDR is turned on", pointing at github.com/clshortfuse/renodx/discussions/630. Psycho V is the default tonemapper (ToneMapType 2: "RenoDX (PsychoV)") of the RenoDX HDR beta for RDR2, `renodx-rdr2vk.addon64` (mqhaji's fork, snapshot release, ReShade API 18 / ImGui 19250, so ReShade 6.8.0 loads it). RenoDX makes its own HDR10 output from the game's SDR image, so it needs Vulkan, the **game's HDR off** and Windows HDR on; the owner chose (decision card) Psycho V by default with a switch back to the game's own HDR.

- Switch on (`PsychoV=1`, default): removes `RenoDX` from ReShade's `[ADDON] DisabledAddons`, adds `Generic Depth` and `Effect Runtime Sync` there (the RenoDX author's recommendation), sets `[renodx-preset1] ToneMapType=2` (RenoDX always starts on preset 1), and the fixed rules write `hdr = false` and API Vulkan into system.xml.
- Switch off: adds `RenoDX` to DisabledAddons (the file stays, so the purge guard doesn't put it back) and writes `hdr = true`.
- Applied at every load, before RenoDX reads its settings (ReShade loads `RDR2Max.addon64` first, by file name), and when the switch changes. RenoDX and the game read these at startup, so a change applies from the next launch.
- Status "HDR (Psycho V)": file missing, running on DX12, RenoDX not running this launch, Windows HDR off, or running.
- `renodx-rdr2vk.addon64` is in the purge-protected file list. RenoDX's sliders (peak brightness etc.) are in its own tab and left to the owner.

## 7. Build and test

### Linux (how it has been built so far)

Needs: `cmake`, a host `g++`, `clang`/`clang++`, and the MinGW-w64 posix-thread toolchain (`x86_64-w64-mingw32-g++-posix`; Debian/Ubuntu package `g++-mingw-w64-x86-64-posix`).

```
# full check (unit tests, vtable slot, cross-compile, exports/imports)
tests/run_tests.sh                      # must end with "ALL CHECKS PASSED"

# addon only
cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win                 # -> build-win/RDR2Max.addon64
```

The MinGW build links statically (`-static`, static libstdc++/winpthread) and
uses `--exclude-all-symbols`, so the addon exports only `AddonInit`,
`AddonUninit`, `NAME`, `DESCRIPTION` and imports only Windows system DLLs
(advapi32, kernel32, msvcrt, ole32, shell32, user32, version, wintrust, bcrypt). `run_tests.sh`
fails if that changes. It also builds `RDR2MaxSetup.exe` and checks that it
carries only the `requireAdministrator` manifest, is a GUI-subsystem exe (no
console flash) and imports only system DLLs.

### Windows build used for 1.4.3

With the installed x64 LLVM-MinGW tools, CMake and Ninja on PATH, run these commands from `RDR2Max-project` in PowerShell. Use a separate build directory so CMake's generated files stay outside the game folder.

```powershell
cmake -S . -B D:/RDR2Max-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DCMAKE_RC_COMPILER=windres
cmake --build D:/RDR2Max-build --target rdr2max_addon
cmake --build D:/RDR2Max-build --target rdr2max_scripthook_asi
```

Close RDR2 before copying the resulting `RDR2Max.addon64` into the game folder and the project's `build` directory. The setup and guard helpers have independent functions and the water-refraction change only needs the add-on. Keep the installed profile in sync as described in the dock test above.

### Windows (Visual Studio 2022, not tried yet)

```
cmake -S . -B build -A x64
cmake --build build --config Release
```

The unit tests are Linux-only (the `rdr2max_tests` target is not built on Windows).

### What is not possible outside the game

The game's code is encrypted on disk, so the black-bar signatures can't be
checked against `RDR2.exe` on disk. Wine 9.0 crashed in this environment, so
there was no Windows runtime test either.

---

## 8. Verified vs not verified

**Verified (by tests or direct inspection):**
- Signature parsing and matching, including wildcards and uniqueness.
- Every profile entry exists in a real v37 system.xml; applying changes only those values, keeps formatting, is idempotent; API switching; capture; unsafe input rejected.
- Picking 310.9.1.0 from the real DLSS Swapper folder names on the PC.
- The DLAA override logic against a fake parameter object.
- The EAT reader and redirect against a real Windows DLL built with MinGW.
- NGX vtable slot 12 under the MSVC ABI.
- The addon's exports and imports.
- The game exe is 1.0.1491.50, the version the signatures were confirmed on.

**Verified in the game (first run, see section 2):** ReShade loads the
addon; both black-bar signatures match once and patch; the DLSS check; the
settings apply and lock; the DLAA export-table redirect and override change the render size.

**Not verified yet:**
- Everything new in 1.5.0-1.5.3: Quick Saves in the game (Script Hook loaded through the ASI loader and the script registration from the worker thread, the save natives, which slot file the checkpoint-type save writes, thumbnails in HDR, the textures in the tab) and the HDR mode (RenoDX loading with RDR2 Max's settings, Psycho V in effect, interaction with DLAA/preset K and with the 1.4.5 fullscreen recovery). The unit tests cover the library, slot placement/undo, thumbnails and the DisabledAddons logic.
- Everything new in 1.4.0: the backup, the guard and its restore, the Steam launch option.
- Everything new in 1.3.0 (section 2): the fixed rules in the game, the RTSS profile write and reload (RTSS was already correct, so the write path has not run), the effects path change, the DLAA/Quality switch.
- The Rockstar overlay filter (section 6.6): the second run hid 1 Home press via window messages; the owner has not confirmed that the overlay stayed closed.
- The second launch, where the game reads the max settings (whether it accepts them all).
- The DLAA fallback path (only used when NGX loads before the addon; it did not happen).
- Whether the first run ended in a crash (see section 2).
- That the game accepts every value in the max profile. Least certain: Reflection, Particle, Water, Water Refraction, Water Reflection and Grass Shadows at Ultra, Water Physics 4, Reflection MSAA 8x. If the game rejects one it may reset it. The fix is "Capture my in-game settings" after setting the menu by hand, or editing `RDR2MaxSettings.ini`.
- How the read-only lock interacts with the game's menu (changes in the menu won't stick while locked; that is expected).

---

## 9. Known risks and how to fix the likely failures

| Symptom | Likely cause | What to do |
|---|---|---|
| No "RDR2 Max" in ReShade's Add-ons tab | ReShade is older than 6.8.0, or not the "full add-on support" build | Install ReShade 6.8.0+ with add-on support for Vulkan (and DX12 if used). Check `ReShade.log` for a load error |
| Add-on listed but failed to load | ABI/SDK mismatch, or a missing import | Read `ReShade.log`; run `tests/run_tests.sh` to confirm exports/imports; try an MSVC build |
| Black bars: "not found" after 10 min | Game updated, or another black-bar mod (ASI) already patched the byte. Both signatures include the original immediate (`01` / `FF`), so a pre-patched byte no longer matches | Remove other black-bar mods first. If none, update `signatures.hpp` (see 6.1). Never use offsets |
| Black bars: "found ... but its byte is 0x.. (expected 0x..)" in the log | Only possible if a signature is changed to wildcard the immediate | Investigate before forcing anything |
| Settings: "N skipped (see ReShade.log)" | A setting name is missing or appears twice in system.xml | Remove or rename that entry in `RDR2MaxSettings.ini` |
| Settings: "could not write system.xml yet" | Game holds the file | It retries on the next change; usually harmless |
| Game resets a value every launch | Value is above what the game allows | Lower it in `RDR2MaxSettings.ini`, or use Capture |
| DLSS: "no valid NVIDIA signature" / "MD5 mismatch" | DLSS Swapper's cached copy is damaged | Re-download that version in DLSS Swapper |
| DLAA: "waiting for NVIDIA's NGX library" forever | DLSS is off in the game, or not an NVIDIA GPU | Turn DLSS on (Force DLAA does this from the next launch) |
| DLAA: "restart the game to force DLAA" | NGX loaded before the addon and the fallback didn't attach | Restart the game |
| Rockstar overlay still opens on Home | Social Club reads keys through a route not filtered | Read the counters in RDR2MaxStatus.txt (section 6.6) and add that route |
| Game misbehaves only with BlockRockstarOverlay on | A filter breaks Social Club | Set `BlockRockstarOverlay=0` and investigate which import is involved |
| Mod files gone and the guard didn't restore them | Steam launch option not set, or set before the guard was installed | Launch once (the add-on installs the guard), then set the launch option; check `RDR2MaxGuard.log` |
| Steam can't start the game after setting the launch option | `RDR2MaxGuard.exe` missing from `%LOCALAPPDATA%\RDR2Max` | Remove the launch option, launch once, set it again |
| NVIDIA profile: "could not read the NVIDIA profiles (NVAPI status ...)" | NVAPI DRS changed or the struct version is refused | Compare `nvidia_drs.cpp` with the current github.com/NVIDIA/nvapi `nvapi.h` |
| NVIDIA profile / RTSS stay "not as wanted" after the helper ran | UAC declined, or the helper failed | Read the `Setup:` lines in RDR2MaxStatus.txt (or RDR2MaxSetup.log); "Fix now" runs it again |
| RTSS: "this RTSS version has no PassiveWait setting" | Key name differs in this RTSS | Open RTSS's `Profiles\Global`, find the passive-wait key, change `kWanted` in `rtss_cfg.hpp` |
| RTSS FPS cap: Attention "RTSS is not running" | RTSS closed | Start RTSS (it usually starts with Windows) |
| Water glitching / flickering, white screen | Seen with 1.4.0 (`taa Off` + `reflectionMSAA 1` forced). Not confirmed which | 1.4.1 turns both off by default. Re-enable one at a time (overlay, Graphics settings) to pin it down; if it persists with both off, reset RDR2's NVIDIA profile and test again |
| Quick Saves: "Script Hook RDR2 is not installed" | One of `ScriptHookRDR2.dll`, `dinput8.dll` (Script Hook's ASI loader) or `RDR2MaxScriptHook.asi` missing from the game folder | Put all three back (the first two from dev-c.com's Script Hook RDR2 zip). ScriptHookRDR2.log in the game folder shows whether Script Hook started. If the game exits with a Script Hook "unsupported version" box, Script Hook needs an update for the game build |
| Quick Save: "the game saved, but no new save file appeared" | The checkpoint save went somewhere else (another profile folder) or wasn't written | Check `Profiles\<id>` times; `active_profile()` picks the folder with the newest SRDR3 file |
| Quick Saves: game crashes on save | The natives' signatures differ from the database | Set the Quick Save keys to "Not set" and AutoSave=0; check the hashes in `quick_save.cpp` against rdr3-nativedb |
| No Psycho V / picture looks SDR | RenoDX not loaded: DX12, `RenoDX` in DisabledAddons, file purged, or Windows HDR off | Read the "HDR (Psycho V)" status line; it names which |
| Crash after long play with Psycho V | Known open RenoDX beta issue (discussion 630) | Switch the overlay's HDR section to "Game's own HDR" and restart |
| DLAA: "could not hook NVIDIA's NGX DLL" | Export names changed in a driver update, or the stub page couldn't be allocated near the DLL | Check exported names of `_nvngx.dll` (in the driver store) against `kExportNames` in `ngx_hook.cpp` |

Safety properties to keep when changing code:
- Never write game memory unless the signature is unique and the original byte is the expected one.
- Never add elements to system.xml; only change existing values.
- Always back up before the first change (system.xml and the DLSS DLL), and write files atomically.
- Never replace a DLL without the MD5, signature and version checks.

---

## 10. Options reference (`ReShade.ini`, section `[RDR2Max]`)

| Key | Default | Meaning |
|---|---|---|
| RemoveBlackBars | true | Patch the two letterbox bytes |
| ForceDLAA | true | true = DLAA, false = DLSS Quality (section 6.9). DLSS is on either way |
| KeepMaxSettings | true | Enforce `RDR2MaxSettings.ini` into system.xml |
| LockSettingsFile | true | Make system.xml read-only (only while KeepMaxSettings is on) |
| AutoInstallDLSS | true | Install newest DLSS from DLSS Swapper at launch |
| DLSSPreset | K | DLSS render preset for every mode: A-F, J, K, or `game` to leave it alone |
| BlockRockstarOverlay | true | Hide Home from Rockstar's Social Club DLLs (section 6.6) |
| ManageNvidiaAndRtss | true | Keep the NVIDIA profile (G-SYNC, driver V-Sync) and the RTSS 120 FPS cap set up (section 6.7) |
| ProtectModFiles | true | Back up the mod files to `%LOCALAPPDATA%\RDR2Max\files` and install the guard (section 6.10) |
| ForceTaaOff | false | Write `taa Off` (the owner's original rule). Off since 1.4.1: suspected cause of water glitches / white screen. Off = `taa High`, which DLSS replaces |
| ReflectionMSAA2x | false | Reflection MSAA 2x. Off since 1.4.1 (second suspect); off = reflection MSAA off |
| ForceExclusiveFullscreen | true | Keep `windowed = 0` (exclusive fullscreen) in system.xml. Off = the screen type is left to the game's menu |
| PsychoV | true | RenoDX with the Psycho V tonemapper (game HDR off, Vulkan). false = the game's own HDR, RenoDX disabled (section 6.12) |
| PinToX3DCcd | true | Lock the game process to the 3D V-Cache CCD on dual-CCD Ryzen X3D chips (1.5.9); nothing on other CPUs |
| PerfectHunting | true | Every wild animal 3 stars, every kill perfect clean, so pelts, carcasses, meat and parts are perfect (1.5.15); live; story mode only; needs Script Hook |
| QuickSavesTabFirst | false | Set by dragging the tabs in the "RDR2 Max" window: 1 = Quick Saves is the first tab and opens first (1.5.12) |
| MatchPeakToScreen | true | With PsychoV: set RenoDX's Peak Brightness (`[renodx-preset1] ToneMapPeakNits`) to the peak the game's screen reports through DXGI, live (1.5.7). false = left to the RenoDX tab |
| QuickSaveKey1..3 | 116 (F5), 0, 0 | Quick Save keys as Windows virtual-key codes; 0 = not set (section 6.11) |
| AutoSave | false | Timed Auto Save |
| AutoSaveMinutes | 10 | 1-60 |
| KeepQuickSaves / KeepAutoSaves | 100 / 15 | How many copies each list keeps (1-100) |
| HideStockEffects | true | Point ReShade's effect path at the empty `Shaders\Active` folder when it is the installer default (section 6.8) |
| PreferredAPI | unchanged | `vulkan`, `dx12` or `unchanged` |
| SettingsXmlPath | (empty) | Override the system.xml path |
| DlssSwapperDllDir | (empty) | Override the DLSS Swapper cache folder |

---

## 11. How to ship a change

1. Edit the source; keep the rules in sections 5.4 and 9.
2. Run `tests/run_tests.sh` until it prints `ALL CHECKS PASSED`. Add a unit test for any new logic that can be tested without Windows.
3. Copy the new `RDR2Max.addon64`, `RDR2MaxSetup.exe` and `RDR2MaxGuard.exe` into the game folder (with the game closed; the module is pinned while the game runs). The game is running when RDR2MaxStatus.txt's "Last updated" is less than a minute old.
4. Update the project copy on the PC (`RDR2Max-project`, including `build\RDR2Max.addon64` and `build\RDR2MaxSetup.exe`) and the shared project folder.
5. Update README.md if behaviour changed, and this file's sections 2 and 8.

## 12. Credits

Black-bar signatures: RDR2FullFrame (hungr1yuri, MIT) and
rdr2-ultrawide-proper-black-bar-fix (rschi, MIT). DLAA technique and NGX
vtable layout: DLSSTweaks (emoose, MIT). NVAPI DRS layouts and IDs: NVIDIA's
public NVAPI SDK (MIT). RTSS profile keys and calls: DynamicFPSLimiter
(SameSalamander5710), facts only. Settings ranges: rdr2_settings_parser
(Jeroen Baert), facts only. ReShade SDK headers (BSD-3) and Dear ImGui headers
(MIT); licence texts are in `third_party/` and `THIRD_PARTY_NOTICES.md`.
