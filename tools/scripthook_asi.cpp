// RDR2MaxScriptHook.asi: makes the game load Script Hook RDR2 at startup.
//
// Script Hook must be loaded the way every RDR2 script mod loads it: by the
// ASI loader (dinput8.dll from the Script Hook package) when the game
// starts, as a dependency of an .asi plugin. RDR2 Max 1.5.1 instead called
// LoadLibrary on ScriptHookRDR2.dll from its worker thread once the game was
// already running, and the game froze during startup (Script Hook's log
// stopped at "INIT: Started"). This plugin does nothing itself: importing
// one Script Hook function makes Windows load ScriptHookRDR2.dll together
// with it, at the normal time. The add-on then finds the loaded DLL and
// registers its Quick Saves script (src/script_hook.cpp).
#include <windows.h>

// scriptWait from Script Hook (mangled name aliased in scripthook_rdr2.def).
extern "C" __declspec(dllimport) void rdr2max_sh_script_wait(DWORD milliseconds);

// Keeps the import referenced so the linker cannot drop it.
extern "C" __declspec(dllexport) void *volatile rdr2max_script_hook_import;
void *volatile rdr2max_script_hook_import = nullptr;

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
		rdr2max_script_hook_import = reinterpret_cast<void *>(&rdr2max_sh_script_wait);
	return TRUE;
}
