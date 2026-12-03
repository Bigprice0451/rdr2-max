/* A stand-in for NVIDIA's _nvngx.dll with the same export names, used to test
   the export table reader against a real PE image. It also imports a user32
   keyboard function, to test the import table reader the Rockstar overlay
   filter uses. Built by tests/run_tests.sh. */
#include <windows.h>
#define EXPORT __declspec(dllexport)
EXPORT int NVSDK_NGX_VULKAN_GetCapabilityParameters(void **p) { *p = 0; return 1; }
EXPORT int NVSDK_NGX_VULKAN_AllocateParameters(void **p) { *p = 0; return 2; }
EXPORT int NVSDK_NGX_D3D12_GetCapabilityParameters(void **p) { *p = 0; return 3; }
EXPORT int NVSDK_NGX_D3D12_AllocateParameters(void **p) { *p = 0; return 4; }
EXPORT short read_home_key(void) { return GetAsyncKeyState(VK_HOME); }
