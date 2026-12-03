RDR2 Max | PC Story Mode
=======================

Install
1. Close the game and extract the contents of this ZIP beside RDR2.exe.
   RDR2Max.addon64, dxgi.dll and RDR2.exe should be in the same folder.
   The ZIP includes ReShade with full add-on support for Vulkan and DX12,
   the ASI loader, Script Hook RDR2, RenoDX and NVIDIA DLSS 310.9.16.0.
   If you already use a newer or preferred nvngx_dlss.dll, keep your copy
   when Windows asks about replacing it. A custom dxgi.dll or dinput8.dll
   from another mod occupies the same filename as the bundled loader.
2. Launch Story Mode normally. Press Home (or your ReShade overlay key)
   and open RDR2 Max. Restart once for the graphics settings RDR2 reads
   before the add-on starts.

What to look for
- Settings: cutscene and cinematic-camera black bars, max graphics and
  water settings, Vulkan/DX12 selection and fullscreen recovery.
- Smooth cloth physics (60 Hz): laundry, flags, tents, straps and other
  simulated cloth update 60 times a second in real time instead of 30-40.
  Switches instantly in Graphics settings.
- Quality preset (Graphics settings): Max (default) or Optimized, a
  lower-cost profile for lighting, shadows, water and grass. In Story Mode,
  click either preset in the RDR2 Max overlay.
  The status line reports when the running renderer has applied the change.
  The switch uses the bundled Script Hook. It recognizes build 1.0.1491.50
  and updates that only change verified executable metadata. If the game's
  graphics code changes, the overlay explains the fallback. The mod can
  still save presets for launch when the settings XML format is supported.
- Skip intro videos (Startup section): the Rockstar logo and other startup
  videos are cut short so the menu comes up sooner. Applies at launch.
- Perfect hunting (Gameplay section): every wild animal is 3 stars and
  every kill is perfect, so pelts, meat and parts are always perfect.
  Story mode only, needs Script Hook RDR2. Switches instantly.
- DLSS and DLAA: pick DLAA at native resolution or DLSS Quality. Preset
  hints are adjustable. For a different DLSS version, close RDR2, replace
  nvngx_dlss.dll next to RDR2.exe with a compatible Super Resolution DLL,
  then relaunch. The tab reports the local file version at startup. The
  driver and DLL determine which modes and presets are supported.
- HDR: the included RenoDX add-on provides Psycho V on Vulkan. Turn on HDR
  in Windows. In RDR2 Max you can match peak brightness to your display,
  adjust HUD brightness or switch to the game's own HDR.
- Quick Saves: F5 to save when the game allows it. Open the Quick Saves
  tab for the screenshot library, loading, undo, timers and retention.
- Performance: optional dual-CCD X3D affinity, NVIDIA G-SYNC / V-Sync
  profile settings and a 120 FPS cap with passive waiting through RTSS.
  The cap needs RivaTuner Statistics Server installed and running. The
  profile helper can request administrator access to apply changes.
- Overlay: the mod can reserve Home for ReShade and hide stock effects.
- Optional launcher purge protection: after the first launch, use Copy launch
  option in the overlay and paste it into Steam's launch options for RDR2.
  On an upgrade with an older guard, clear the old launch option for the
  first launch, then copy it again with protection enabled.

After a game update, check the Live graphics preset row. If the settings file
has a new schema, the mod pauses XML edits and reports it. If Script Hook
reports that the updated game is unsupported at startup, install a compatible
Script Hook RDR2 release for the new game build. Third-party loaders can need
updates of their own.

If an option is missing or shows Attention, read the status beside it or
open RDR2MaxStatus.txt in the game folder. If the entire tab is missing,
check ReShade.log for RDR2 Max and check asiloader.log for RDR2MaxPortable.asi. Keep the RDR2Max-vulkan folder beside RDR2.exe.

Uninstall
In the overlay, use Restore original to restore your graphics settings.
Clear the RDR2 Max Steam launch option, close the game, and remove
RDR2MaxPortable.asi, RDR2Max-vulkan, RDR2Max.addon64, RDR2MaxGuard.exe, RDR2MaxSetup.exe and RDR2MaxScriptHook.asi.
Remove renodx-rdr2vk.addon64 only if you installed it with this package.
Remove dxgi.dll, dinput8.dll and ScriptHookRDR2.dll only if no other mod
uses those copies. To return to stock DLSS, verify the game's files in your
launcher. The RDR2 Max readme and RDR2Max-docs can also be removed.
Quick Saves are under Saved Games\RDR2Max QuickSaves. Keep that folder to
keep your library. Driver and RTSS profile changes can be edited in their
respective applications.

RenoDX for RDR2 (Vulkan beta), by Musa Haji and the RenoDX contributors:
https://github.com/clshortfuse/renodx/discussions/630
Third-party credits and licenses are in RDR2Max-docs.
