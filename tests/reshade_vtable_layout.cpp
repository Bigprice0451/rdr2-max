// Compiled by tests/run_tests.sh with clang in MSVC ABI mode
// (-triple x86_64-pc-windows-msvc -fdump-vtable-layouts) against ReShade's
// own headers, to confirm the vtable slots src/reshade_abi.hpp calls through.
#include <reshade_api.hpp>

struct Runtime : reshade::api::effect_runtime {};
void touch(reshade::api::effect_runtime *runtime, reshade::api::device *device)
{
	runtime->capture_screenshot(nullptr);
	device->destroy_resource({ 0 });
}
