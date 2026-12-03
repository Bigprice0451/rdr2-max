# RDR2 Max (ReShade add-on)

A ReShade add-on for Red Dead Redemption 2 (PC, story mode) that:

- **Removes the cutscene black bars** (letterbox and the ultrawide pillarbox) so cutscenes and the cinematic camera fill the screen at native resolution.
- **Keeps the max graphics profile applied.** From 1.4.4, the mod enforces High Water Refraction Quality whenever KeepMaxSettings is enabled, including with older and captured profiles. On the tested Vulkan/DLAA setup, Ultra made the dock water glow red and green and caused whole-screen white flashes. Water Reflection Quality defaults to High in 1.4.5 following a second test at Maclean’s House. [Dock comparison and settings for existing installations](DLSS-FLASHING-HANDOFF.md).
- **Switches between Vulkan and DirectX 12.** You need to restart the game, and your max settings carry over.
- **Reads the game-folder DLSS version at startup.** Players can replace the Super Resolution DLL with the game closed.
- **DLAA or DLSS Quality**, your choice in the overlay: DLAA renders at your native resolution, DLSS Quality at about two thirds of it (faster).
- **Your graphics rules, enforced:** exclusive fullscreen (option `ForceExclusiveFullscreen`), TAA and DLSS sharpening off, base MSAA and FXAA off, reflection MSAA off (2x and TAA off are opt-in since 1.4.1, see below), in-game V-Sync and triple buffering off, NVIDIA Reflex off. If the game ever changes one, the add-on puts it back and logs it.
- **G-SYNC with driver V-Sync, and a 120 FPS RTSS cap with passive waiting**: the add-on checks RDR2's NVIDIA profile and RTSS profile at every launch and fixes them when needed.
- **Forces DLSS preset K** (a transformer model) for every DLSS mode, DLAA included. You can pick another preset in the overlay.
- **Stops Home opening the Rockstar (Social Club) overlay**, so Home only opens ReShade.
- **Hides ReShade's stock effects** you don't use, without deleting them.
- **Quick Saves** (1.5.0): F5 saves the story at any moment the game allows, with a picture of that moment, into a library you load from in the overlay; optional timed Auto Save. A port of the Death Stranding "Director's Cut QuickSaves" mod. Needs Script Hook RDR2.
- **Smooth cloth physics at 60 Hz** (1.5.14): laundry, flags, tents, sacks, rifle straps and other simulated cloth update 60 times a second in real time instead of the game's 30 to 40. Switches live.
- **Perfect hunting** (1.5.15): every wild animal is a 3-star animal and every kill is perfect, so you always get the perfect pelt and perfect meat and parts, whatever weapon or shot. Switches live.
- 1.5.16 fixes the game crashing whenever the overlay was opened with Home (since 1.5.12).
- **Skip intro videos** (1.5.17): the videos the game plays while it starts, like the Rockstar Games logo, are cut to a single frame, so you reach the menu sooner. Applies at launch.
- **HDR with RenoDX's Psycho V** (1.5.0), on by default, with a switch back to the game's own HDR.
- **Survives the Rockstar launcher's purge:** keeps a backup of every mod file outside the game folder, and a Steam launch wrapper puts back anything deleted before the game starts.

Everything is controlled from an **RDR2 Max** tab in the ReShade overlay (Home key by default).

> Story mode only. Some features change the game's memory in a running process. Never use this in Red Dead Online.

### Fullscreen after Alt+Tab

With **Keep every setting at max** and **Exclusive fullscreen** enabled, the mod keeps RDR2’s saved screen type at Fullscreen. On returning to the game it checks the main window’s output against the last focused sample. If HDR, the renderer’s exclusive-mode request, or full monitor coverage dropped during the switch, it allows the game a moment to recover, then requests fullscreen once using RDR2’s Alt+Enter shortcut. Normal Alt+Tab and access to other windows still work. Search `RDR2MaxStatus.txt` for `Fullscreen:` to see a recovery request and its outcome. The color-space and window checks describe the game output; the display driver controls physical ownership of the monitor. HDR colour after Alt+Tab is kept by the NVIDIA profile's present method (see G-SYNC below), not by this check.

### Perfect hunting

**Gameplay > Perfect hunting (every kill is 3 stars)**, on by default, switches live. Option `PerfectHunting` in `ReShade.ini`. Story mode only; needs Script Hook RDR2 (the same files Quick Saves uses).

RDR2 grades a kill from two values on the animal: its quality (1, 2 or 3 stars, what Study shows) and its damage cleanliness (poor, good or perfect, lowered by every hit and by the wrong weapon). Skinning or looting computes the pelt and the loot (meat, feathers, antlers and other parts) from those two. A Script Hook script (`src/perfect_hunting.cpp`, its own script fiber) runs four times a second, goes through the peds the game has loaded and sets every wild animal to 3 stars and perfect cleanliness whenever the game has lowered them, so whatever you shoot it with, the carcass is perfect by the time you reach it. Legendary animals, your horses and dogs, people and animals already skinned are left alone (`src/hunting_rules.cpp`, unit tested). It only uses game natives looked up by hash, so it keeps working after game updates as long as Script Hook supports the build. Status line: `Perfect hunting` in the overlay and `RDR2MaxStatus.txt`.

### Skip intro videos

**Startup > Skip intro videos**, on by default, applies at launch. Option `SkipIntroVideos` in `ReShade.ini`.

RDR2 opens every Bink video it plays through one call to `bink2w64.dll!BinkOpenWithOptions`. While the game is starting, the add-on routes that one call through its own code (`src/intro_skip.cpp`; the game code and the trick are explained in `src/intro_skip_rules.hpp`), which opens the video normally and, for a startup video, tells the game it is one frame long, so the startup sequence moves on as if it had finished. The menu's background video (`RDR2_Launch_Standalone_*`) and effect videos are never touched. Once that menu video starts, or 3 minutes after launch, the game's original call is put back, so nothing of this stays in the game afterwards. Every video opened during startup is logged ("Intro skip: skipped ..." / "played ..."). Status line: `Skip intro videos`.

### Smooth cloth physics (60 Hz)

**Graphics settings > Smooth cloth physics (60 Hz)**, on by default, switches live. Option `Cloth60Hz` in `ReShade.ini`.

What the game does (found by reverse engineering a memory snapshot of RDR2 1.0.1491.50; the code is encrypted on disk): the cloth manager gives every simulated cloth a countdown. Each frame it subtracts the frame time; while the result is above zero it skips that cloth, and when it reaches zero it simulates one step and **resets** the countdown to 25 ms. Each step is a Verlet step with a fixed time step of 1/60 s (the integrator's only use of that constant). Because of the reset, the leftover time is thrown away, so the real rate depends on your frame rate:

| Frame rate | Stock steps per second | With the option |
| --- | --- | --- |
| 45 FPS | 22 | 45 (every frame) |
| 60 FPS | 30 | 60 |
| 92 FPS | 30 | 60 |
| 120 FPS | 40 | 60 |
| 144 FPS | 36 | 60 |
| 240 FPS | 34 | 60 |

What the option does: the reset becomes "carry the leftover time, one step per 1/60 s" (`countdown = max(leftover + 1/60, 0)`). Each step still moves the cloth 1/60 s, so 60 steps a second is exactly real time. Cloth can never run faster than real time: at most one step happens per frame, and only once 1/60 s of real time has built up. No interpolation is needed for that reason. The cost is cloth CPU time going from 30-40 to 60 steps a second.

How it is applied: the add-on finds the countdown code by byte signature (`cloth_patch.hpp`, checked against the real bytes in the unit tests) after the game decrypts its code, puts a small piece of code within 2 GB of the game, and swaps the 10-byte reset instruction for a 5-byte jump with one atomic compare-exchange, so a game thread running that code at the same moment sees either the old or the new instruction. That piece of code starts with an on/off byte: the checkbox flips it, and when it is off the game's original reset instruction runs. The patch is only installed once the option is on, re-checked every second, and left alone (option reported as failed) if anything else changes those bytes. If a game update changes the code, the status line says the timer was not found and cloth keeps the game's timing.

Not verified in the game yet: how it looks (the owner tests). Which cloth uses this path: environment and prop cloth (laundry, flags, tents, sacks) and the rifle strap were reported as low-rate; whether character clothing such as coats also goes through it is not known.

### X3D CCD lock

On a dual-CCD Ryzen X3D (7950X3D, 7900X3D, 9950X3D, 9900X3D) the add-on keeps the game on the CCD with the 3D V-Cache, every launch (**CPU** section, on by default). It finds that CCD from Windows' cache information, so nothing needs setting up. Single-CCD chips and other CPUs are left alone.

### Quick Saves

A **Quick Saves** tab in the RDR2 Max window of the ReShade overlay (next to Settings). Everything happens there; the game's own save menus are never used.

- **Save toast:** while you play, a small notice at the top of the screen shows "Saving...", then "Quick Save saved" or "Auto Save saved" with the save's name, or "... not made" with the reason, like the Death Stranding mod's notice.

- **Saving:** press a Quick Save key (F5 by default; up to three keys, set in the tab). The game makes a silent checkpoint save, which the add-on copies into its library with a picture of the moment you pressed the key. Saving is refused, with the reason shown, during cutscenes, missions, combat, loading screens, the pause menu, while wanted, and in Red Dead Online.
- **Auto Save:** off by default; every 1 to 60 minutes. When it falls due at a moment you can't save, it waits.
- **Library:** `Saved Games\RDR2Max QuickSaves`, Quick and Auto lists, each keeping the last 100 / 15 (adjustable; lowering asks first).
- **Load:** makes the chosen save your most recent game save, in an empty manual slot when there is one, otherwise the oldest manual slot after backing it up. **Undo load** puts the slot back. Your autosave slot is never touched. RDR2 has no way for a mod to load a save directly, so the game loads it: Story mode continues from it.
- **Needs Script Hook RDR2** for saving: `ScriptHookRDR2.dll` and its ASI loader `dinput8.dll` from dev-c.com, plus RDR2 Max's `RDR2MaxScriptHook.asi`, in the game folder. The `.asi` makes the game load Script Hook at startup. Without it the tab says so, and loading still works.

The Quick Saves worker reads the library at startup, after save jobs, and up to once every five seconds while the Quick Saves tab is visible. During ordinary play it checks profile availability separately, so a large library does not cause periodic reads of every entry or the manual slot's Undo checksum. The render thread shares the worker's latest read-only list until a refresh replaces it. A save made or renamed outside the mod is picked up on the next refresh when the tab is open.

### HDR: Psycho V

The **HDR** section of the RDR2 Max tab chooses between **Psycho V** (default) and **the game's own HDR**. Psycho V is the default look of the RenoDX HDR mod (`renodx-rdr2vk.addon64`, a beta). RenoDX makes the HDR itself, so the add-on keeps the game's own HDR setting off and the game on Vulkan; turn on HDR in Windows. With Psycho V on, **Match peak brightness to my screen** (on by default) sets RenoDX's Peak Brightness to the peak your screen reports to Windows (the Windows HDR Calibration app's result if you ran it), live, and shows what it read. A **UI brightness** slider (HUD, menus, map and subtitles, in nits, default 203) sets RenoDX's UI Brightness from the RDR2 Max tab; it changes the HUD live and is kept for the next launch (it is the same setting as UI Brightness in the **RenoDX** tab). RenoDX's other brightness sliders are in its own **RenoDX** tab. The other choice disables RenoDX and turns the game's HDR on. Either applies from the next launch.

## Install

Extract the player ZIP beside `RDR2.exe` and start Story Mode. Open RDR2 Max in the ReShade overlay (Home by default). Restart once for the graphics settings. The player guide covers upgrades, per-feature requirements, and uninstall. [Player guide](release/RDR2%20Max%20-%20Readme.txt).

## How each feature works, and why it survives game updates

Nothing uses a hard-coded address. Each feature checks what it finds before it changes anything. When a check fails, the overlay shows a clear message and the feature stays off. The other features keep working.

### Cutscene black bars

RDR2 renders the full image and then draws the bars on top. Two one-byte switches in the game's code (`mov byte ptr [..], 1` and `mov byte ptr [..], 0xFF`) turn the bars on. The add-on finds both by **byte signature** every time the game starts. It retries for up to 10 minutes, because the game decrypts its code while it loads. It then:
- refuses to patch if a signature matches more than once,
- refuses to patch if the byte is not the expected value,
- sets the byte to 0, re-checks it every second and puts it back if the game restores it,
- restores the original byte when you untick the option.

The signatures come from two open-source (MIT) projects that confirmed them on RDR2 1.0.1491.50. That is the version installed on this PC. See the credits below.

On ultrawide, removing the bars shows the full frame the game renders, so cutscenes look a little wider than the director framed them. That is the trade-off with every bar-removal mod.

### Max settings

The game's settings live in `Documents\Rockstar Games\Red Dead Redemption 2\Settings\system.xml`. The add-on:
- holds the values from **`RDR2MaxSettings.ini`** (created next to the game on first run) in that file. It changes only those values and keeps the game's own formatting and every other setting byte for byte,
- re-applies them whenever the game rewrites the file,
- optionally locks the file read-only (**on by default**). This is what actually stops the resets. While the file is locked, changes you make in the game's menu won't stick,
- backs up your original file once, to `system.xml.rdr2max-backup`. **Restore original** puts it back.

If a game update renames or removes a setting, that one entry is skipped and named in `ReShade.log`. The add-on never adds settings the game doesn't know about.

The built-in profile sets every quality option to its top level and every detail slider to its maximum: geometry and grass LOD, water physics, 16x anisotropic filtering, tree tessellation, full-resolution SSAO, unlocked volumetric raymarch resolution, and so on. It leaves your resolution, HDR, refresh rate, motion blur and resolution scale alone.

On top of that, your fixed rules always apply, whatever `RDR2MaxSettings.ini` says: DLSS on (Quality, which becomes DLAA if you chose DLAA), DLSS sharpening 0, TAA left at the game's High (DLSS replaces it), TAA sharpening 0, base MSAA and FXAA off, reflection MSAA off, in-game V-Sync off, triple buffering off, Reflex off. Every value the add-on puts back is logged as `Max settings: reverted <setting>: <old> -> <new>`.

**Quality preset (1.5.18):** two buttons under "Keep every setting at max". **Max (default)** holds `RDR2MaxSettings.ini` as described above. **Optimized (more FPS)** lays a fixed list over it (`kOptimizedProfileBody` in `src/default_profile.hpp`): the r/PCRedDead "RDR2 overall recommended graphical settings" post, moved up to High wherever the post settles for Medium (Lighting, Reflection, Water, Near Volumetric Resolution, Water Reflection, Fur), Water Physics 3/4, Geometry LOD 3/5 (`lodScale` 0.9), Grass LOD 6/10 (`grassLod` 2.0), Volumetric Lighting/Shadows/Grass Shadows/POM High, Full-Resolution AO and Unlocked Raymarch off, Tree Tessellation kept on (owner overrides the post), and reflection MSAA 2x. Settings the list does not name keep the Max value, and the fixed rules above (DLSS, no MSAA/FXAA, sharpening 0, refraction High) still win. Saved as `GraphicsPreset=max|optimized` in ReShade.ini. In 1.5.19 the two radio buttons also submit the quality settings to the running game. In Story Mode select either profile in the RDR2 Max overlay. The line under the buttons reports the result. The selected profile is also saved for the next launch. Captured Max values are honored; for switchable keys missing from a partial hand-edited profile, returning to Max uses their built-in defaults. This switch uses the bundled Script Hook and the settings layout of game build 1.0.1491.50. Renderer API and HDR mode changes retain their separate restart behavior. [Implementation and verification](re/live-quality.md).

**To use your own "max":** untick "Keep every setting at max", set the game's menu how you want it, press **Capture my in-game settings**, then tick it again. You can also edit `RDR2MaxSettings.ini` directly.

### Vulkan / DirectX 12

The add-on writes your choice to `<API>` in `system.xml`, and it holds that value just like the max settings. The game switches on the next launch. The overlay shows what is running now and what will run next.

### Drop-in DLSS and portable ReShade

At startup the add-on reads the Windows file version from `nvngx_dlss.dll` beside the game executable and displays it in the DLSS section and status report. RDR2 and NVIDIA load the DLL. The mod and purge guard leave that file to the player. Legacy updater keys in ReShade.ini are ignored. Replace the DLL while RDR2 is closed, then relaunch.

On Windows the game's ASI loader loads `RDR2MaxPortable.asi` before graphics initialization. Its implementation in `tools/portable_reshade.cpp` adds the bundled Vulkan manifest directory to the process's layer search path and requests the explicit RDR2 Max ReShade layer. The manifest uses a relative Windows path to the same game-local `dxgi.dll` used by DX12. The bootstrap disables the standard implicit ReShade layer for this process to avoid loading two runtimes. It writes no registry or persistent environment settings. Check `asiloader.log` for the bootstrap and the first line of `ReShade.log` for the local DLL path. Keep both the bootstrap and manifest when updating the bundled runtime.

### DLAA or DLSS Quality

This works the same way as DLSSTweaks' ForceDLAA. When the game asks NVIDIA's NGX library which resolution to render at for DLSS (`OutWidth`/`OutHeight`), the add-on answers with the full output size. DLSS then runs at 1.0 scale, which is DLAA. The hook sits on NVIDIA's own `_nvngx.dll` (a stable, public interface every DLSS game uses), not on RDR2's code, so game updates don't affect it. Turning DLAA on also switches DLSS on in `system.xml` (Quality mode, which then becomes DLAA). Picking **DLSS Quality** instead turns that override off, so DLSS renders at the game's Quality resolution. Either choice applies whenever the game sets up DLSS: at launch, or when you change resolution or the DLSS setting in the menu (change it and back to switch without restarting).

### DLSS preset K

Just before the game creates DLSS, the add-on writes preset K into the `DLSS.Hint.Render.Preset.<mode>` hints for all six modes (DLAA, Quality, Balanced, Performance, Ultra Performance, Ultra Quality) and reads them back. It does this through the same NVIDIA NGX hook as DLAA, the way DLSSTweaks does. Preset K needs DLSS 310 or newer; the ZIP includes 310.9.16.0. The status line says whether all six hints read back. Choose another preset, or "Game default", in the overlay, or set `DLSSPreset=` in `ReShade.ini`.

### Rockstar overlay off

Rockstar's Social Club overlay opens on Home, the same key as ReShade, and Rockstar has no setting to change or remove it. The add-on hides the Home key from Rockstar's Social Club DLLs (the ones loaded from `...\Rockstar Games\Social Club\`) and from nothing else. It does this by pointing their keyboard-reading Windows imports (key state, raw input, window subclassing, keyboard hooks) at filters. The game, ReShade and the launcher's sign-in are not touched. The status line shows how many Home presses it hid, and by which route.

In the second test run it hid one Home press, through window messages. If the overlay still opens, the status report shows which routes saw nothing. If the game misbehaves, untick the option or set `BlockRockstarOverlay=0` in `ReShade.ini`.

### G-SYNC, driver V-Sync and the RTSS 120 FPS cap

- **NVIDIA profile for RDR2.exe:** G-SYNC allowed, G-SYNC mode "fullscreen and windowed", V-Sync "Force on", and "Vulkan/OpenGL present method" set to "Prefer layered on DXGI Swapchain" so HDR keeps its colour after Alt+Tab (1.5.4). In-game V-Sync stays off; with G-SYNC, driver V-Sync only stops tearing at the top of the range.
- **RTSS profile for RDR2.exe:** frame limit 120, passive waiting on.

The add-on checks both at every launch, read-only. When one is wrong, it starts `RDR2MaxSetup.exe` from the game folder. Windows asks once for administrator rights, because the NVIDIA profile database and RTSS's folder in Program Files need them. The helper sets both, tells RTSS to reload, and writes `RDR2MaxSetup.log`; the add-on copies that into its report. It does this automatically at most once per launch (so a "No" isn't asked again), and **Fix now** in the overlay runs it on demand. NVIDIA profile changes apply from the next launch; RTSS applies straight away. RTSS has to be running for the cap to work.

Not touched: the NVIDIA Control Panel's "Enable G-SYNC" tick box for your monitor. That's a monitor setting, not part of a game profile, so it needs to stay ticked there.

### Hidden ReShade effects

ReShade's installer lists every effect it downloaded. The add-on points ReShade at an empty `reshade-shaders\Shaders\Active` folder instead, so the Home tab only shows effects you put there. Nothing is deleted: to use an effect, copy its `.fx` file into `Active` together with `ReShade.fxh` and `ReShadeUI.fxh` (most effects include them). It only changes the installer's default path, so a path you set yourself is kept. Turn it off with `HideStockEffects=0`.

### Purge protection

The Rockstar launcher can delete files it doesn't recognise from the game folder. At every launch the add-on copies everything this setup needs (the add-on, RDR2MaxSetup.exe, RDR2MaxGuard.exe, `RDR2MaxSettings.ini`, `ReShade.ini`, `ReShadePreset.ini`, the `reshade-shaders` folder, the bundled loaders, Vulkan manifest and RenoDX) to `%LOCALAPPDATA%\RDR2Max\files`, and installs `RDR2MaxGuard.exe` in `%LOCALAPPDATA%\RDR2Max`.

Set this once in Steam, after the first launch with the add-on (RDR2 > Properties > General > Launch options; the overlay has a **Copy launch option** button):

`"C:\Users\<you>\AppData\Local\RDR2Max\RDR2MaxGuard.exe" %command%`

From then on, every launch from Steam goes through the guard. It puts back any backed-up file that is missing from the game folder, then starts the game and waits for it. It never overwrites a file that exists, never asks for admin, and never stops the game from starting. What it restored is in `%LOCALAPPDATA%\RDR2Max\RDR2MaxGuard.log` and in the add-on's status report. The overlay row "Protected from launcher purge" shows whether the game was started through the guard.

## Update compatibility

The quality switch verifies the running game's graphics interfaces before it submits either preset. The original executable and updates with matching program content and only verified metadata differences are supported. Changed graphics code requires validation for that build. Compatible XML profiles still apply at the next launch. See [the live quality implementation notes](re/live-quality.md).

The XML worker accepts recognized RDR2 settings documents through revision 37. A new revision, an incomplete document, or a changed root pauses XML writes and capture. Restore checks the revision of the original backup against the current file. The worker checks again after the game's file changes. Extend the recognized schema only after checking a real settings file and adding a fixture in `tests/data`.

The optional purge guard uses the installation in the launch command when available and confirms that the target contains `RDR2.exe`. Missing files are restored with an atomic move that preserves a file installed concurrently by the launcher or the player. The guard excludes `nvngx_dlss.dll`. From the project directory, run `python tests/test_guard_update.py <built-guard.exe> <scratch-directory>` on Windows to exercise upgrade and library-move cases with disposable fixtures. Script Hook, ReShade and RenoDX can require their own compatible releases after a game or driver update.

## Release 1.5.13 verification

On Windows, all 349 core checks passed. The archive was extracted and checked against its file list. A normal Steam launch of RDR2 1.0.1491.50 on Vulkan loaded the game-folder dxgi.dll through the portable layer. RDR2 Max reported both black-bar patches, 3440x1440 native DLAA, the local DLSS version 310.9.16.0, active Psycho V HDR and Script Hook ready for Quick Saves. No story save was made during this startup test. Autosave, profile editing and purge protection were disabled for this launch and the prior settings restored afterwards.

In isolated Windows processes, the packaged DXGI proxy created a DX12 device and the local explicit Vulkan layer created a Vulkan instance without a ReShade.ini. RDR2 itself was tested on Vulkan. The startup DLSS status code identified 310.9.1.0 and 310.9.16.0 after a manual replacement, left both file hashes intact, and reported missing and unreadable version data separately. The packaged guard restored a missing mod settings file but skipped a stale DLSS backup with the game DLL present or absent.

## Historical verification

Tested on the build machine (Linux), with `tests/run_tests.sh` (all pass):
- the add-on cross-compiles with MinGW-w64 with no warnings in its own code. It exports exactly `AddonInit`, `AddonUninit`, `NAME` and `DESCRIPTION`, and imports only Windows system DLLs,
- 205 unit checks:
  - signature parsing and matching,
  - every max-profile entry exists in a real v37 `system.xml`, and applying the profile changes only those values (idempotent, formatting preserved),
  - API switching, capture, and rejection of malformed input,
  - the DLAA override and the preset K hints against a fake NGX parameter block,
  - the export-table redirect against a real Windows DLL,
  - the import-table reader used for the Rockstar overlay filter, against a real Windows DLL,
  - the status report (feature lines, log trimming),
  - your fixed rules (TAA, sharpening, MSAA, V-Sync, triple buffering, Reflex) winning over an old profile,
  - reading and editing RTSS profile files,
- the setup helper is checked to carry an administrator manifest, have no console window and import only Windows system DLLs,
- the NGX vtable slots the DLAA hook (Get, 12) and the preset (Set, 4) use, checked against clang's implementation of the MSVC ABI. It also matches DLSSTweaks.

**Tested in the game (2026-12-01, versions 1.0.0 and 1.1.0):** ReShade 6.8.0 loaded the add-on, both black-bar switches were found and removed, DLAA made DLSS render at the full 3440x1440, the settings were written and locked, and the Rockstar filter hid a Home press. **Run in the game with 1.3.0:** preset K (all six hints read back), the NVIDIA profile fix through the helper and its admin prompt, the RTSS check, and the fixed rules (six settings put back). **Run with 1.4.0:** backup of the mod files, hidden effects, NVIDIA profile active; water glitched and the screen went white, so 1.4.1 stops forcing TAA off and reflection MSAA 2x. **Not yet run:** 1.4.1, the guard's restore (needs the Steam launch option) and the DLAA/Quality switch.

Before you play, know that:
- the black-bar signatures were confirmed by their authors on the same game build you have (1.0.1491.50). They can't be found in `RDR2.exe` on disk, because the code is encrypted until the game runs,
- the max values for a few options (Reflection, Particle, Water, Grass Shadows at Ultra; Water Physics 4) come from the settings format and community references, not from this game install's menu. If the game rejects one, it may reset that setting. Use **Capture my in-game settings** to lock in exactly what your menu allows,
- the add-on is built with MinGW and deliberately uses only ReShade's C exports and its ImGui function table, which are compiler-independent. You can build it with Visual Studio too (see below).

If something fails, the overlay says what, and so does `ReShade.log` (look for lines starting `[RDR2 Max]`).

You don't have to copy anything out by hand. While the game runs, the add-on keeps a report next to `RDR2.exe`:
- **`RDR2MaxStatus.txt`**: the state of every feature (Active / Working / Attention / Failed / Off with the reason), the game version, the running and next API, the options, and every add-on message from this launch. It's rewritten whenever something changes and at least every 10 seconds, so "Last updated" shows when the game was last running.
- **`RDR2MaxStatus.previous.txt`**: the same report from the launch before. After the "restart once" step, the two files show both launches.

## Packaging the Windows release

Build all Windows targets with 64-bit MinGW in Release mode, including both ASI plugins. Then run the following from the project root, supplying your build and runtime paths.

```powershell
python tools/package_nexus.py "D:\RDR2Max-build\nexus-release" ".." "C:\ProgramData\ReShade\ReShade64.dll" "D:\Mod Projects\RDR2 Max"
```

The packager reads an explicit file list and checks third-party SHA-256 digests. Update the expected digests and notices when you deliberately change a bundled runtime. Personal INIs, save data, unrelated installed mods, game executables and logs stay outside the archive. The included DLSS DLL is the install-time baseline. A player can replace it after extraction.

## Building

- **Windows (Visual Studio 2022):** `cmake -S . -B build -A x64`, then `cmake --build build --config Release`
- **Linux cross-compile:** `cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release && cmake --build build-win`
- MinGW Release builds drop unused code and strip debug symbols (1.5.10), so the add-on is about 2 MB; build `Debug` to keep symbols for debugging.
- **Tests:** `tests/run_tests.sh`. Needs cmake, g++/clang and `x86_64-w64-mingw32-gcc-posix`.

Options are stored in `ReShade.ini`, in the `[RDR2Max]` section:
- `RemoveBlackBars`, `ForceDLAA` (1 = DLAA, 0 = DLSS Quality), `KeepMaxSettings`, `LockSettingsFile`, `BlockRockstarOverlay`, `ManageNvidiaAndRtss`, `HideStockEffects`, `ProtectModFiles`, `ForceExclusiveFullscreen` (1 = keep the game in exclusive fullscreen), `GraphicsPreset` (`max` or `optimized`, 1.5.18), `ForceTaaOff` and `ReflectionMSAA2x` (both 0 since 1.4.1: forcing TAA off and reflection MSAA 2x came right before water glitching and a white screen, so they are opt-in)
- `Cloth60Hz` (1.5.14, default 1): cloth physics at 60 steps a second in real time; 0 = the game's own timing
- `SkipIntroVideos` (1.5.17, default 1): cut the startup videos (Rockstar logo etc.) to one frame; 0 = the full intro
- `PerfectHunting` (1.5.15, default 1): every wild animal 3 stars and every kill perfect (pelt, meat, parts); 0 = the game's own grading
- `QuickSavesTabFirst` (1.5.12): set by dragging the tabs in the "RDR2 Max" window; whichever tab is first opens when the overlay starts
- `DLSSPreset` = `A`-`F`, `J`, `K` (default) or `game`
- `PreferredAPI` = `vulkan`, `dx12` or `unchanged`
- optional settings path override: `SettingsXmlPath`

## Credits and licences

- Black-bar signatures: [RDR2FullFrame](https://github.com/hungr1yuri/RDR2FullFrame) by hungr1yuri (MIT) and [rdr2-ultrawide-proper-black-bar-fix](https://github.com/ReneSchimmelpfennig/rdr2-ultrawide-proper-black-bar-fix) by rschi (MIT).
- DLAA technique and NGX vtable layout: [DLSSTweaks](https://github.com/emoose/DLSSTweaks) by emoose (MIT).
- NVIDIA profile settings, IDs and structures: NVIDIA's public [NVAPI SDK](https://github.com/NVIDIA/nvapi) (MIT).
- RTSS profile keys and the reload call: [DynamicFPSLimiter](https://github.com/SameSalamander5710/DynamicFPSLimiter), facts only.
- Settings value ranges: [rdr2_settings_parser](https://github.com/Forceflow/rdr2_settings_parser) by Jeroen Baert. The add-on uses facts from it, no code.
- ReShade add-on SDK headers (`third_party/reshade`, BSD-3-Clause) and Dear ImGui header (`third_party/imgui`, MIT). Their licence files are included.
