#include "windows_hdr.hpp"
#include <windows.h>
#include <vector>

namespace rdr2max::windows_hdr
{
	std::optional<bool> enabled()
	{
		UINT32 path_count = 0, mode_count = 0;
		if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS || path_count == 0)
			return std::nullopt;
		std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
		std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
		if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS)
			return std::nullopt;
		bool any_answer = false;
		for (UINT32 i = 0; i < path_count; ++i)
		{
			DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO info {};
			info.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
			info.header.size = sizeof(info);
			info.header.adapterId = paths[i].targetInfo.adapterId;
			info.header.id = paths[i].targetInfo.id;
			if (DisplayConfigGetDeviceInfo(&info.header) != ERROR_SUCCESS)
				continue;
			any_answer = true;
			if (info.advancedColorEnabled)
				return true;
		}
		return any_answer ? std::optional<bool>(false) : std::nullopt;
	}
}
