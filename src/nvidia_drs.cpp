#include "nvidia_drs.hpp"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <memory>

namespace rdr2max::nvidia_drs
{
	namespace
	{
		// ---- NVAPI types, from NVIDIA's nvapi.h (github.com/NVIDIA/nvapi),
		// which declares NVDRS_SETTING under #pragma pack(4). The header's
		// unions also have NvU64/NvF32 members; they are left out here, which
		// keeps the same size (12320) and offsets under that packing.
		using NvU32 = uint32_t;
		using NvStatus = int32_t;
		using NvDRSSessionHandle = void *;
		using NvDRSProfileHandle = void *;

		constexpr NvStatus kNvOk = 0;
		constexpr NvStatus kNvInvalidUserPrivilege = -137; // NVAPI_INVALID_USER_PRIVILEGE
		constexpr NvStatus kNvSettingNotFound = -160;      // NVAPI_SETTING_NOT_FOUND
		constexpr NvStatus kNvProfileNotFound = -163;      // NVAPI_PROFILE_NOT_FOUND
		constexpr NvStatus kNvExecutableNotFound = -166;   // NVAPI_EXECUTABLE_NOT_FOUND

		constexpr size_t kUnicodeStringMax = 2048; // NVAPI_UNICODE_STRING_MAX
		constexpr size_t kBinaryDataMax = 4096;    // NVAPI_BINARY_DATA_MAX
		using NvUnicodeString = uint16_t[kUnicodeStringMax];

		struct NvBinarySetting
		{
			NvU32 valueLength;
			uint8_t valueData[kBinaryDataMax];
		};

		struct NvDrsSettingV1
		{
			NvU32 version;
			NvUnicodeString settingName;
			NvU32 settingId;
			NvU32 settingType;     // NVDRS_SETTING_TYPE: 0 = DWORD
			NvU32 settingLocation; // NVDRS_SETTING_LOCATION
			NvU32 isCurrentPredefined;
			NvU32 isPredefinedValid;
			union { NvU32 u32PredefinedValue; NvBinarySetting binaryPredefinedValue; NvUnicodeString wszPredefinedValue; };
			union { NvU32 u32CurrentValue; NvBinarySetting binaryCurrentValue; NvUnicodeString wszCurrentValue; };
		};
		static_assert(sizeof(NvDrsSettingV1) == 12320, "NVDRS_SETTING_V1 layout");

		struct NvDrsApplicationV1
		{
			NvU32 version;
			NvU32 isPredefined;
			NvUnicodeString appName;
			NvUnicodeString userFriendlyName;
			NvUnicodeString launcher;
		};
		static_assert(sizeof(NvDrsApplicationV1) == 12296, "NVDRS_APPLICATION_V1 layout");

		// MAKE_NVAPI_VERSION(type, ver) = sizeof(type) | (ver << 16)
		constexpr NvU32 make_version(size_t size, NvU32 ver) { return static_cast<NvU32>(size) | (ver << 16); }
		constexpr NvU32 kSettingVersion = make_version(sizeof(NvDrsSettingV1), 1);
		constexpr NvU32 kApplicationVersion = make_version(sizeof(NvDrsApplicationV1), 1);
		constexpr NvU32 kDwordType = 0; // NVDRS_DWORD_TYPE

		// ---- functions, looked up by nvapi_QueryInterface (nvapi_interface.h)
		using QueryInterfaceFn = void *(*)(NvU32 id);
		using InitializeFn = NvStatus (*)();
		using CreateSessionFn = NvStatus (*)(NvDRSSessionHandle *);
		using SessionFn = NvStatus (*)(NvDRSSessionHandle);
		using FindApplicationFn = NvStatus (*)(NvDRSSessionHandle, const uint16_t *app_name, NvDRSProfileHandle *, NvDrsApplicationV1 *);
		using GetSettingFn = NvStatus (*)(NvDRSSessionHandle, NvDRSProfileHandle, NvU32 id, NvDrsSettingV1 *);
		using SetSettingFn = NvStatus (*)(NvDRSSessionHandle, NvDRSProfileHandle, NvDrsSettingV1 *);

		struct Api
		{
			InitializeFn initialize = nullptr;
			CreateSessionFn create_session = nullptr;
			SessionFn destroy_session = nullptr;
			SessionFn load_settings = nullptr;
			SessionFn save_settings = nullptr;
			FindApplicationFn find_application = nullptr;
			GetSettingFn get_setting = nullptr;
			SetSettingFn set_setting = nullptr;
		};

		bool load_api(Api &api)
		{
			HMODULE module = GetModuleHandleW(L"nvapi64.dll");
			if (module == nullptr)
				module = LoadLibraryW(L"nvapi64.dll"); // kept loaded; NVAPI is refcounted and the driver owns it
			if (module == nullptr)
				return false;
			const auto query = reinterpret_cast<QueryInterfaceFn>(reinterpret_cast<void *>(GetProcAddress(module, "nvapi_QueryInterface")));
			if (query == nullptr)
				return false;
			api.initialize = reinterpret_cast<InitializeFn>(query(0x0150E828));          // NvAPI_Initialize
			api.create_session = reinterpret_cast<CreateSessionFn>(query(0x0694D52E));   // NvAPI_DRS_CreateSession
			api.destroy_session = reinterpret_cast<SessionFn>(query(0xDAD9CFF8));        // NvAPI_DRS_DestroySession
			api.load_settings = reinterpret_cast<SessionFn>(query(0x375DBD6B));          // NvAPI_DRS_LoadSettings
			api.save_settings = reinterpret_cast<SessionFn>(query(0xFCBC7E14));          // NvAPI_DRS_SaveSettings
			api.find_application = reinterpret_cast<FindApplicationFn>(query(0xEEE566B2)); // NvAPI_DRS_FindApplicationByName
			api.get_setting = reinterpret_cast<GetSettingFn>(query(0x73BF8338));         // NvAPI_DRS_GetSetting
			api.set_setting = reinterpret_cast<SetSettingFn>(query(0x577DD202));         // NvAPI_DRS_SetSetting
			return api.initialize && api.create_session && api.destroy_session && api.load_settings && api.save_settings &&
				api.find_application && api.get_setting && api.set_setting;
		}

		std::string hex(NvU32 value)
		{
			char text[16];
			std::snprintf(text, sizeof(text), "0x%08X", value);
			return text;
		}

		// Names for the values we may read back, for readable logs.
		std::string value_name(const WantedSetting &wanted, NvU32 value, bool present)
		{
			if (!present)
				return "driver default";
			if (value == wanted.value)
				return wanted.value_name;
			switch (wanted.id)
			{
			case 0x00A879CF:
				if (value == 0x60925292) return "Use the 3D application setting";
				if (value == 0x08416747) return "Force off";
				break;
			case 0x10A879CF:
				if (value == 1) return "Force off";
				if (value == 2) return "Disallow";
				if (value == 3) return "ULMB";
				if (value == 4) return "Fixed refresh";
				break;
			case 0x1194F158:
				if (value == 0) return "Disabled";
				if (value == 1) return "Fullscreen only";
				break;
			case 0x20D690F8:
				if (value == 0) return "Prefer native";
				if (value == 2) return "Auto";
				break;
			default:
				break;
			}
			return hex(value);
		}

		// Closes the session on every path.
		struct Session
		{
			const Api &api;
			NvDRSSessionHandle handle = nullptr;
			~Session() { if (handle) api.destroy_session(handle); }
		};
	}

	Report enforce(const wchar_t *exe_path, bool write)
	{
		Report report;
		Api api;
		if (!load_api(api) || api.initialize() != kNvOk)
		{
			report.outcome = Outcome::NoNvapi;
			report.summary = "NVIDIA driver interface (NVAPI) not available";
			return report;
		}

		Session session { api };
		NvStatus status = api.create_session(&session.handle);
		if (status == kNvOk)
			status = api.load_settings(session.handle);
		if (status != kNvOk)
		{
			report.outcome = Outcome::Error;
			report.summary = "could not read the NVIDIA profiles (NVAPI status " + std::to_string(status) + ")";
			return report;
		}

		// The structs are large (12 KB each); keep them off the stack.
		auto application = std::make_unique<NvDrsApplicationV1>();
		// NVIDIA recommends the full path ("always returns the profile the
		// driver will apply"); the bare file name is the fallback.
		NvDRSProfileHandle profile = nullptr;
		const std::wstring path = exe_path;
		const size_t slash = path.find_last_of(L"\\/");
		const std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
		for (const std::wstring &candidate : { path, name })
		{
			NvUnicodeString name_buffer = {};
			for (size_t i = 0; i < candidate.size() && i + 1 < kUnicodeStringMax; ++i)
				name_buffer[i] = static_cast<uint16_t>(candidate[i]);
			std::memset(application.get(), 0, sizeof(*application));
			application->version = kApplicationVersion;
			profile = nullptr;
			status = api.find_application(session.handle, name_buffer, &profile, application.get());
			if (status == kNvOk && profile != nullptr)
				break;
		}
		if (status != kNvOk || profile == nullptr)
		{
			const bool not_found = status == kNvExecutableNotFound || status == kNvProfileNotFound;
			report.outcome = not_found ? Outcome::NoProfile : Outcome::Error;
			report.summary = not_found ? "the NVIDIA driver has no profile for " + std::string(name.begin(), name.end())
			                           : "could not find the game's NVIDIA profile (NVAPI status " + std::to_string(status) + ")";
			return report;
		}

		auto setting = std::make_unique<NvDrsSettingV1>();
		int wrong = 0;
		bool wrote_any = false;
		for (const WantedSetting &wanted : kWanted)
		{
			std::memset(setting.get(), 0, sizeof(*setting));
			setting->version = kSettingVersion;
			status = api.get_setting(session.handle, profile, wanted.id, setting.get());
			const bool present = status == kNvOk && setting->settingType == kDwordType;
			const NvU32 current = present ? setting->u32CurrentValue : 0;
			if (status != kNvOk && status != kNvSettingNotFound)
			{
				report.details.push_back(std::string(wanted.name) + ": could not read (NVAPI status " + std::to_string(status) + ")");
				++wrong;
				continue;
			}
			if (present && current == wanted.value)
				continue;

			++wrong;
			const std::string change = std::string(wanted.name) + ": " + value_name(wanted, current, present) + " -> " + wanted.value_name;
			if (!write)
			{
				report.details.push_back(change);
				continue;
			}
			std::memset(setting.get(), 0, sizeof(*setting));
			setting->version = kSettingVersion;
			setting->settingId = wanted.id;
			setting->settingType = kDwordType;
			setting->u32CurrentValue = wanted.value;
			status = api.set_setting(session.handle, profile, setting.get());
			report.details.push_back(change + (status == kNvOk ? "" : " (failed, NVAPI status " + std::to_string(status) + ")"));
			wrote_any = wrote_any || status == kNvOk;
		}

		if (wrong == 0)
		{
			report.outcome = Outcome::Ok;
			report.summary = "G-SYNC allowed (fullscreen and windowed), V-Sync forced on and Vulkan presented through DXGI (keeps HDR after Alt+Tab) in RDR2's NVIDIA profile";
			return report;
		}
		if (!write)
		{
			report.outcome = Outcome::NeedsAdmin;
			report.summary = std::to_string(wrong) + " NVIDIA profile setting(s) not as wanted (fixing needs administrator rights)";
			return report;
		}
		if (!wrote_any)
		{
			report.outcome = Outcome::Error;
			report.summary = "could not change RDR2's NVIDIA profile";
			return report;
		}

		status = api.save_settings(session.handle);
		if (status != kNvOk)
		{
			report.outcome = status == kNvInvalidUserPrivilege ? Outcome::NeedsAdmin : Outcome::Error;
			report.summary = status == kNvInvalidUserPrivilege
				? std::to_string(wrong) + " NVIDIA profile setting(s) not as wanted; saving needs administrator rights"
				: "could not save the NVIDIA profile (NVAPI status " + std::to_string(status) + ")";
			return report;
		}
		report.outcome = Outcome::Fixed;
		report.summary = "fixed " + std::to_string(wrong) + " setting(s) in RDR2's NVIDIA profile; the driver uses them from the next launch";
		return report;
	}
}
