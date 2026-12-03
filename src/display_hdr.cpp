#include "display_hdr.hpp"
#include "win_util.hpp"

#include <dxgi1_6.h>
#include <vector>

namespace rdr2max::display_hdr
{
	namespace
	{
		template <typename T>
		struct Releaser
		{
			T *p = nullptr;
			~Releaser() { if (p) p->Release(); }
		};

		// "\\.\DISPLAY1" -> the monitor's own name from the display configuration.
		std::wstring friendly_name(const wchar_t *gdi_name)
		{
			UINT32 path_count = 0, mode_count = 0;
			if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS || path_count == 0)
				return {};
			std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
			std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
			if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS)
				return {};
			for (UINT32 i = 0; i < path_count; ++i)
			{
				DISPLAYCONFIG_SOURCE_DEVICE_NAME source {};
				source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
				source.header.size = sizeof(source);
				source.header.adapterId = paths[i].sourceInfo.adapterId;
				source.header.id = paths[i].sourceInfo.id;
				if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || lstrcmpiW(source.viewGdiDeviceName, gdi_name) != 0)
					continue;
				DISPLAYCONFIG_TARGET_DEVICE_NAME target {};
				target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
				target.header.size = sizeof(target);
				target.header.adapterId = paths[i].targetInfo.adapterId;
				target.header.id = paths[i].targetInfo.id;
				if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS && target.monitorFriendlyDeviceName[0])
					return target.monitorFriendlyDeviceName;
			}
			return {};
		}
	}

	Screen query(HMONITOR monitor)
	{
		Screen screen;
		if (!monitor)
			return screen;
		// dxgi.dll is always loaded in the game already (the game and ReShade use it).
		const HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
		if (!dxgi)
			return screen;
		using CreateFactoryFn = HRESULT(WINAPI *)(REFIID, void **);
		const auto create_factory = reinterpret_cast<CreateFactoryFn>(reinterpret_cast<void *>(GetProcAddress(dxgi, "CreateDXGIFactory1")));
		Releaser<IDXGIFactory1> factory;
		if (create_factory && SUCCEEDED(create_factory(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory.p))))
		{
			for (UINT a = 0; !screen.found; ++a)
			{
				Releaser<IDXGIAdapter1> adapter;
				if (factory.p->EnumAdapters1(a, &adapter.p) != S_OK)
					break;
				for (UINT o = 0; !screen.found; ++o)
				{
					Releaser<IDXGIOutput> output;
					if (adapter.p->EnumOutputs(o, &output.p) != S_OK)
						break;
					Releaser<IDXGIOutput6> output6;
					DXGI_OUTPUT_DESC1 desc {};
					if (FAILED(output.p->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void **>(&output6.p))) ||
						FAILED(output6.p->GetDesc1(&desc)) || desc.Monitor != monitor)
						continue;
					screen.found = true;
					screen.hdr_on = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
					screen.max_nits = desc.MaxLuminance;
					screen.max_full_frame_nits = desc.MaxFullFrameLuminance;
					screen.min_nits = desc.MinLuminance;
					const std::wstring name = friendly_name(desc.DeviceName);
					screen.name = win::to_utf8(name.empty() ? std::wstring(desc.DeviceName) : name);
				}
			}
		}
		FreeLibrary(dxgi);
		return screen;
	}
}
