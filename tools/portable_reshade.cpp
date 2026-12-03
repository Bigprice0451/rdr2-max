// The ASI loader runs before RDR2 creates its graphics device. Advertise the
// bundled Vulkan layer only to this process. DX12 uses the same local dxgi.dll.
#include <windows.h>
#include <string>

namespace
{
	std::wstring environment(const wchar_t *key)
	{
		const DWORD size = GetEnvironmentVariableW(key, nullptr, 0);
		if (!size) return {};
		std::wstring value(size, L'\0');
		const DWORD length = GetEnvironmentVariableW(key, value.data(), size);
		if (length >= size) return {};
		value.resize(length);
		return value;
	}

	bool prepend(const wchar_t *key, std::wstring value)
	{
		const std::wstring previous = environment(key);
		if (!previous.empty())
			value += L";" + previous;
		return SetEnvironmentVariableW(key, value.c_str()) != FALSE;
	}

	bool configure(HINSTANCE self)
	{
		std::wstring path(32768, L'\0');
		const DWORD length = GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size()));
		if (!length || length >= path.size()) return false;
		path.resize(length);
		const auto slash = path.rfind(L'\\');
		if (slash == std::wstring::npos) return false;
		path.resize(slash);
		const std::wstring folder = path + L"\\RDR2Max-vulkan";
		if (GetFileAttributesW((folder + L"\\ReShade.json").c_str()) == INVALID_FILE_ATTRIBUTES ||
			GetFileAttributesW((path + L"\\dxgi.dll").c_str()) == INVALID_FILE_ATTRIBUTES)
			return false;

		// An existing VK_LAYER_PATH overrides VK_ADD_LAYER_PATH. In either
		// case keep the other search paths and requested layers intact.
		const wchar_t *key = environment(L"VK_LAYER_PATH").empty() ? L"VK_ADD_LAYER_PATH" : L"VK_LAYER_PATH";
		if (!prepend(key, folder) || !prepend(L"VK_INSTANCE_LAYERS", L"VK_LAYER_RDR2Max_ReShade"))
			return false;
		// The standard system ReShade manifest has this opt-out. Our explicit
		// layer has a different name and shares the game-folder DXGI module.
		return SetEnvironmentVariableW(L"DISABLE_VK_LAYER_reshade_1", L"1") != FALSE;
	}
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH && !configure(self))
		OutputDebugStringW(L"RDR2 Max: portable ReShade layer unavailable. Check dxgi.dll and RDR2Max-vulkan\\ReShade.json.\n");
	return TRUE;
}
