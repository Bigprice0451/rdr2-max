#!/usr/bin/env bash
# Runs every check that can run without Windows or the game:
#  1. unit tests (native build),
#  2. export- and import-table readers against a real PE DLL built with MinGW,
#  3. the NGX and ReShade API vtable slots, using clang's implementation of the MSVC ABI,
#  4. a cross-compile of the addon itself, and a check of its exports/imports.
# Needs: cmake, a host C++ compiler, clang, x86_64-w64-mingw32-gcc-posix.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${BUILD_DIR:-$ROOT/build-test}"
mkdir -p "$OUT"

echo "== unit tests"
cmake -S "$ROOT" -B "$OUT/host" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$OUT/host" -j >/dev/null
x86_64-w64-mingw32-gcc-posix -shared -O1 -o "$OUT/fake_nvngx.dll" "$ROOT/tests/data/fake_nvngx.c" -luser32
RVA=$(x86_64-w64-mingw32-nm "$OUT/fake_nvngx.dll" | awk '/ T NVSDK_NGX_VULKAN_GetCapabilityParameters$/{print $1}')
BASE=$(x86_64-w64-mingw32-objdump -p "$OUT/fake_nvngx.dll" | awk '/^ImageBase/{print $2}')
RVA_HEX=$(printf '%x' $((16#$RVA - 16#$BASE)))
"$OUT/host/rdr2max_tests" "$ROOT/tests/data" "$OUT/fake_nvngx.dll" "$RVA_HEX"

echo "== NGX parameter vtable slot (MSVC ABI via clang)"
LAYOUT=$(clang++ -cc1 -triple x86_64-pc-windows-msvc -fms-extensions -fdump-vtable-layouts -emit-llvm -o /dev/null -x c++ "$ROOT/tests/msvc_vtable_layout.cpp" 2>&1)
SLOT=$(echo "$LAYOUT" | awk "/VFTable indices for 'NVSDK_NGX_Parameter'/{t=1} t&&/Get\(const char \*, unsigned int \*\)/&&!s{print \$1; s=1}")
WANT=$(grep -oP 'kSlotGetUI = \K[0-9]+' "$ROOT/src/ngx_params.hpp")
if [ "$SLOT" != "$WANT" ]; then echo "FAIL: MSVC puts Get(unsigned int*) at slot $SLOT, code uses $WANT"; exit 1; fi
echo "Get(const char*, unsigned int*) is slot $SLOT, matches src/ngx_params.hpp"
SET_SLOT=$(echo "$LAYOUT" | awk "/VFTable indices for 'NVSDK_NGX_Parameter'/{t=1} t&&/Set\(const char \*, unsigned int\)/&&!s{print \$1; s=1}")
SET_WANT=$(grep -oP 'kSlotSetUI = \K[0-9]+' "$ROOT/src/ngx_params.hpp")
if [ "$SET_SLOT" != "$SET_WANT" ]; then echo "FAIL: MSVC puts Set(unsigned int) at slot $SET_SLOT, code uses $SET_WANT"; exit 1; fi
echo "Set(const char*, unsigned int) is slot $SET_SLOT, matches src/ngx_params.hpp"

echo "== ReShade API vtable slots (MSVC ABI via clang, ReShade's own headers)"
RS_LAYOUT=$(clang++ -cc1 -triple x86_64-pc-windows-msvc -fms-extensions -fms-compatibility -std=c++17 -fdump-vtable-layouts -emit-llvm -o /dev/null \
	-nostdsysteminc -I "$ROOT/tests/msvc_stubs" -I "$ROOT/third_party/reshade/include" -x c++ "$ROOT/tests/reshade_vtable_layout.cpp" 2>&1)
# check_slot <class> <method signature as clang prints it> <constant in src/reshade_abi.hpp>
check_slot() {
	local got want
	got=$(echo "$RS_LAYOUT" | awk -v cls="$1" -v sig="$2" '
		/^VFTable indices for /{t=(index($0, "for '"'"'reshade::api::" cls "'"'"'")>0); next}
		t && index($0, sig) && !s {print $1; s=1}')
	want=$(grep -oP "$3 = \K[0-9]+" "$ROOT/src/reshade_abi.hpp")
	if [ -z "$got" ] || [ "$got" != "$want" ]; then echo "FAIL: $1 $2 is slot '$got', src/reshade_abi.hpp uses $3 = $want"; exit 1; fi
}
check_slot device_object "device_object::get_device()" kSlotRuntimeGetDevice
check_slot effect_runtime "effect_runtime::get_back_buffer(uint32_t)" kSlotRuntimeGetBackBuffer
check_slot effect_runtime "effect_runtime::get_current_back_buffer_index() const" kSlotRuntimeGetCurrentBackBufferIndex
check_slot effect_runtime "effect_runtime::capture_screenshot(void *)" kSlotRuntimeCaptureScreenshot
check_slot effect_runtime "effect_runtime::get_screenshot_width_and_height(uint32_t *, uint32_t *) const" kSlotRuntimeGetScreenshotSize
check_slot device "device::create_resource(const resource_desc &" kSlotDeviceCreateResource
check_slot device "device::destroy_resource(resource)" kSlotDeviceDestroyResource
check_slot device "device::get_resource_desc(resource) const" kSlotDeviceGetResourceDesc
check_slot device "device::create_resource_view(resource" kSlotDeviceCreateResourceView
check_slot device "device::destroy_resource_view(resource_view)" kSlotDeviceDestroyResourceView
echo "ReShade effect_runtime/device slots match src/reshade_abi.hpp"

echo "== ImGui calls that return ImVec2/ImVec4 by value (MSVC/MinGW ABI)"
# ReShade's ImGui is built with MSVC, which returns ImVec2/ImVec4 through a
# hidden pointer; a MinGW caller expects registers and passes none, so such a
# call writes through a garbage pointer and crashes the game (1.5.12-1.5.15:
# GetItemRectMin crashed on every Home press). Only lines marked
# "abi-checked" (the MSVC-build branch of a wrapper) may name these functions.
BYVAL=$(grep -oP 'IMGUI_API\s+ImVec[24]\s+\K\w+(?=\()' "$ROOT/third_party/imgui/imgui.h" | sort -u | paste -sd'|')
[ -n "$BYVAL" ] || { echo "FAIL: could not list ImVec2/ImVec4-returning ImGui functions"; exit 1; }
BAD=$(grep -nPH "ImGui::($BYVAL)\s*\(" "$ROOT"/src/*.cpp "$ROOT"/src/*.hpp | grep -vP ':\d+:\s*//' | grep -v 'abi-checked' || true)
if [ -n "$BAD" ]; then echo "FAIL: ImGui call returning ImVec2/ImVec4 by value (use an MSVC-convention wrapper, see last_item_left_x):"; echo "$BAD"; exit 1; fi
echo "no by-value ImVec2/ImVec4 ImGui calls ($(echo "$BYVAL" | tr '|' '\n' | wc -l) functions checked)"

echo "== cross-compile addon"
cmake -S "$ROOT" -B "$OUT/win" -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw-w64-x86_64.cmake" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$OUT/win" -j 2>&1 | grep -E "src/.*(warning|error)" && { echo "FAIL: warnings in our sources"; exit 1; } || true
ADDON="$OUT/win/RDR2Max.addon64"
test -f "$ADDON"
EXPORTS=$(x86_64-w64-mingw32-objdump -p "$ADDON" | awk '/\[Ordinal\/Name Pointer\] Table/{t=1;next} t&&NF==0{t=0} t{print $NF}' | sort | tr '\n' ' ')
[ "$EXPORTS" = "AddonInit AddonUninit DESCRIPTION NAME " ] || { echo "FAIL: unexpected exports: $EXPORTS"; exit 1; }
IMPORTS=$(x86_64-w64-mingw32-objdump -p "$ADDON" | awk '/DLL Name/{print tolower($3)}' | sort | tr '\n' ' ')
for dll in $IMPORTS; do
	case "$dll" in advapi32.dll|kernel32.dll|msvcrt.dll|ole32.dll|shell32.dll|user32.dll|version.dll|wintrust.dll|bcrypt.dll) ;; *) echo "FAIL: unexpected import $dll"; exit 1;; esac
done
echo "exports: $EXPORTS"
echo "imports: $IMPORTS(Windows system DLLs only)"
echo "addon: $ADDON"

echo "== setup helper"
SETUP="$OUT/win/RDR2MaxSetup.exe"
test -f "$SETUP"
grep -q 'level="requireAdministrator"' "$SETUP" || { echo "FAIL: RDR2MaxSetup.exe has no requireAdministrator manifest"; exit 1; }
if grep -q 'level="asInvoker"' "$SETUP"; then echo "FAIL: RDR2MaxSetup.exe also carries an asInvoker manifest"; exit 1; fi
SETUP_HEADERS=$(x86_64-w64-mingw32-objdump -p "$SETUP")
grep -q "Subsystem.*Windows GUI" <<< "$SETUP_HEADERS" || { echo "FAIL: RDR2MaxSetup.exe should have no console window"; exit 1; }
SETUP_IMPORTS=$(x86_64-w64-mingw32-objdump -p "$SETUP" | awk '/DLL Name/{print tolower($3)}' | sort | tr '\n' ' ')
for dll in $SETUP_IMPORTS; do
	case "$dll" in advapi32.dll|kernel32.dll|msvcrt.dll|ole32.dll|shell32.dll|version.dll) ;; *) echo "FAIL: unexpected setup import $dll"; exit 1;; esac
done
echo "setup: $SETUP (requireAdministrator, imports: $SETUP_IMPORTS)"

echo "== purge guard"
GUARD="$OUT/win/RDR2MaxGuard.exe"
test -f "$GUARD"
if grep -q 'requireAdministrator' "$GUARD"; then echo "FAIL: RDR2MaxGuard.exe must not ask for admin (Steam starts it)"; exit 1; fi
GUARD_HEADERS=$(x86_64-w64-mingw32-objdump -p "$GUARD")
grep -q "Subsystem.*Windows GUI" <<< "$GUARD_HEADERS" || { echo "FAIL: RDR2MaxGuard.exe should have no console window"; exit 1; }
GUARD_IMPORTS=$(x86_64-w64-mingw32-objdump -p "$GUARD" | awk '/DLL Name/{print tolower($3)}' | sort | tr '\n' ' ')
for dll in $GUARD_IMPORTS; do
	case "$dll" in advapi32.dll|kernel32.dll|msvcrt.dll|ole32.dll|shell32.dll|version.dll) ;; *) echo "FAIL: unexpected guard import $dll"; exit 1;; esac
done
echo "guard: $GUARD (no admin, imports: $GUARD_IMPORTS)"
echo "== Script Hook loader plugin"
ASI="$OUT/win/RDR2MaxScriptHook.asi"
test -f "$ASI"
ASI_DUMP=$(x86_64-w64-mingw32-objdump -p "$ASI")
ASI_IMPORTS=$(awk '/DLL Name/{print tolower($3)}' <<< "$ASI_DUMP" | sort | tr '\n' ' ')
for dll in $ASI_IMPORTS; do
	case "$dll" in kernel32.dll|msvcrt.dll|scripthookrdr2.dll) ;; *) echo "FAIL: unexpected .asi import $dll"; exit 1;; esac
done
grep -q "scripthookrdr2.dll" <<< "$ASI_IMPORTS" || { echo "FAIL: RDR2MaxScriptHook.asi does not import ScriptHookRDR2.dll"; exit 1; }
grep -q '?scriptWait@@YAXK@Z' <<< "$ASI_DUMP" || { echo "FAIL: RDR2MaxScriptHook.asi does not import scriptWait by its mangled name"; exit 1; }
echo "asi: $ASI (imports: $ASI_IMPORTS)"
echo "ALL CHECKS PASSED"
