#include "ngx_hook.hpp"
#include "ngx_params.hpp"
#include "pe_exports.hpp"
#include "options.hpp"
#include "status.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <array>
#include <atomic>
#include <utility>
#include <cstring>
#include <cwchar>

namespace rdr2max::ngx_hook
{
	namespace
	{
		using ParamsFn = int32_t (*)(void **out_parameters);
		using DestroyFn = int32_t (*)(void *parameters);

		// Every export that returns an NVSDK_NGX_Parameter* to the game.
		constexpr const char *kExportNames[] = {
			"NVSDK_NGX_VULKAN_GetCapabilityParameters",
			"NVSDK_NGX_VULKAN_AllocateParameters",
			"NVSDK_NGX_VULKAN_GetParameters",
			"NVSDK_NGX_D3D12_GetCapabilityParameters",
			"NVSDK_NGX_D3D12_AllocateParameters",
			"NVSDK_NGX_D3D12_GetParameters",
			"NVSDK_NGX_D3D11_GetCapabilityParameters",
			"NVSDK_NGX_D3D11_AllocateParameters",
			"NVSDK_NGX_D3D11_GetParameters",
		};
		constexpr size_t kExportCount = std::size(kExportNames);

		std::atomic<ParamsFn> g_originals[kExportCount] = {};
		std::atomic<bool> g_redirected { false };
		std::atomic<int> g_redirect_failures { 0 };

		bool g_started = false;
		bool g_fallback_mode = false;
		ULONGLONG g_fallback_since = 0;
		ULONGLONG g_fallback_last_try = 0;
		void *g_notification_cookie = nullptr;

		bool write_pointer_protected(void **slot, void *value)
		{
			DWORD old_protect = 0;
			if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old_protect))
				return false;
			*slot = value;
			DWORD ignored = 0;
			VirtualProtect(slot, sizeof(void *), old_protect, &ignored);
			return true;
		}

		void on_parameters(void *parameters)
		{
			switch (ngx::hook_parameter_object(parameters, &write_pointer_protected))
			{
			case ngx::HookResult::Installed:
				log(LogLevel::Info, "DLAA: attached to an NGX parameter block");
				break;
			case ngx::HookResult::WriteFailed:
				log(LogLevel::Error, "DLAA: could not write the NGX parameter vtable");
				break;
			case ngx::HookResult::TooManyVtables:
				log(LogLevel::Warning, "DLAA: more NGX parameter classes than expected; ignoring the extra one");
				break;
			default:
				break;
			}
		}

		// One wrapper per export so each knows which original to call.
		template <size_t Index>
		int32_t params_wrapper(void **out_parameters)
		{
			const ParamsFn original = g_originals[Index].load();
			const int32_t result = original(out_parameters);
			if (ngx::succeeded(result) && out_parameters != nullptr && *out_parameters != nullptr)
				on_parameters(*out_parameters);
			return result;
		}

		template <size_t... I>
		constexpr auto make_wrappers(std::index_sequence<I...>)
		{
			return std::array<ParamsFn, sizeof...(I)> { { &params_wrapper<I>... } };
		}
		constexpr auto kWrappers = make_wrappers(std::make_index_sequence<kExportCount>());

		// ---- DLSS creation: write the render preset hints just before NGX
		// reads them. Vulkan has two entry points (CreateFeature and
		// CreateFeature1, the one NVIDIA's helper header uses).
		using CreateFeatureFn = int32_t (*)(void *command, int32_t feature, void *parameters, void **out_handle);
		using CreateFeature1Fn = int32_t (*)(void *device, void *command, int32_t feature, void *parameters, void **out_handle);

		std::atomic<void *> g_create_originals[4] = {};
		constexpr const char *kCreateNames[] = {
			"NVSDK_NGX_VULKAN_CreateFeature",
			"NVSDK_NGX_VULKAN_CreateFeature1",
			"NVSDK_NGX_D3D12_CreateFeature",
			"NVSDK_NGX_D3D11_CreateFeature",
		};
		constexpr size_t kCreateCount = std::size(kCreateNames);
		std::atomic<int32_t> g_preset_requested { 0 }; // last preset written (0 = none yet)

		void before_create(int32_t feature, void *parameters)
		{
			if (feature != ngx::kFeatureSuperSampling)
				return;
			const uint32_t preset = ngx::forced_preset();
			if (preset == ngx::kPresetDefault)
				return;
			ngx::apply_preset(parameters, preset);
			g_preset_requested = static_cast<int32_t>(preset);
		}

		template <size_t Index>
		int32_t create_wrapper(void *command, int32_t feature, void *parameters, void **out_handle)
		{
			before_create(feature, parameters);
			return reinterpret_cast<CreateFeatureFn>(g_create_originals[Index].load())(command, feature, parameters, out_handle);
		}

		int32_t create1_wrapper(void *device, void *command, int32_t feature, void *parameters, void **out_handle)
		{
			before_create(feature, parameters);
			return reinterpret_cast<CreateFeature1Fn>(g_create_originals[1].load())(device, command, feature, parameters, out_handle);
		}

		void *const kCreateWrappers[kCreateCount] = {
			reinterpret_cast<void *>(&create_wrapper<0>),
			reinterpret_cast<void *>(&create1_wrapper),
			reinterpret_cast<void *>(&create_wrapper<2>),
			reinterpret_cast<void *>(&create_wrapper<3>),
		};

		// Every redirected export, in stub order: the parameter getters, then the creators.
		constexpr size_t kRedirectCount = kExportCount + kCreateCount;
		const char *redirect_name(size_t i) { return i < kExportCount ? kExportNames[i] : kCreateNames[i - kExportCount]; }
		void *redirect_wrapper(size_t i) { return i < kExportCount ? reinterpret_cast<void *>(kWrappers[i]) : kCreateWrappers[i - kExportCount]; }
		void set_redirect_original(size_t i, void *original)
		{
			if (i < kExportCount)
				g_originals[i] = reinterpret_cast<ParamsFn>(original);
			else
				g_create_originals[i - kExportCount] = original;
		}

		// The export table stores 32-bit offsets from the DLL base, so the code
		// it points to must sit within 4 GB above it. Our own DLL can be
		// anywhere, hence a page of `jmp [rip+0]; dq target` stubs placed just
		// after the image.
		uint8_t *allocate_stub_page(uintptr_t image_base, uint32_t image_size)
		{
			SYSTEM_INFO info {};
			GetSystemInfo(&info);
			const uintptr_t granularity = info.dwAllocationGranularity;
			uintptr_t candidate = (image_base + image_size + granularity - 1) & ~(granularity - 1);
			const uintptr_t limit = image_base + 0x7FFF0000ull;
			for (; candidate < limit; candidate += granularity)
			{
				MEMORY_BASIC_INFORMATION mbi {};
				if (VirtualQuery(reinterpret_cast<LPCVOID>(candidate), &mbi, sizeof(mbi)) != sizeof(mbi) || mbi.State != MEM_FREE)
					continue;
				if (void *page = VirtualAlloc(reinterpret_cast<LPVOID>(candidate), info.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
					return static_cast<uint8_t *>(page);
			}
			return nullptr;
		}

		// Runs inside the loader notification (loader lock held): only memory
		// and protection calls, no LoadLibrary, no waiting on other threads.
		void redirect_exports(HMODULE module)
		{
			uint8_t *const base = reinterpret_cast<uint8_t *>(module);
			const uint32_t image_size = pe::image_size(base);
			if (image_size == 0)
			{
				g_redirect_failures++;
				return;
			}

			constexpr size_t kStubSize = 16; // FF 25 00000000 + 8-byte address, padded
			uint8_t *stubs = nullptr;
			int redirected = 0;

			for (size_t i = 0; i < kRedirectCount; ++i)
			{
				const auto slot = pe::find_export(base, redirect_name(i));
				if (!slot || slot->is_forwarder || slot->rva == 0)
					continue; // not every driver exports every API; that is fine
				if (stubs == nullptr && (stubs = allocate_stub_page(reinterpret_cast<uintptr_t>(base), image_size)) == nullptr)
				{
					g_redirect_failures++;
					return;
				}

				uint8_t *stub = stubs + i * kStubSize;
				const uint64_t target = reinterpret_cast<uint64_t>(redirect_wrapper(i));
				const uint8_t jump[6] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
				std::memcpy(stub, jump, sizeof(jump));
				std::memcpy(stub + sizeof(jump), &target, sizeof(target));

				set_redirect_original(i, base + slot->rva);

				const uint64_t stub_rva = reinterpret_cast<uintptr_t>(stub) - reinterpret_cast<uintptr_t>(base);
				DWORD old_protect = 0;
				if (stub_rva > 0xFFFFFFFFull || !VirtualProtect(slot->function_rva, sizeof(uint32_t), PAGE_READWRITE, &old_protect))
				{
					g_redirect_failures++;
					continue;
				}
				*slot->function_rva = static_cast<uint32_t>(stub_rva);
				DWORD ignored = 0;
				VirtualProtect(slot->function_rva, sizeof(uint32_t), old_protect, &ignored);
				++redirected;
			}

			if (stubs != nullptr)
			{
				DWORD ignored = 0;
				VirtualProtect(stubs, kStubSize * kRedirectCount, PAGE_EXECUTE_READ, &ignored);
				FlushInstructionCache(GetCurrentProcess(), stubs, kStubSize * kRedirectCount);
			}
			if (redirected > 0)
				g_redirected = true;
		}

		// ntdll's loader notification types (documented on MSDN, not in the SDK headers).
		struct UnicodeString { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
		struct DllNotificationData { ULONG Flags; const UnicodeString *FullDllName; const UnicodeString *BaseDllName; PVOID DllBase; ULONG SizeOfImage; };
		using NotificationFn = VOID(CALLBACK *)(ULONG reason, const DllNotificationData *data, PVOID context);
		using RegisterFn = LONG(NTAPI *)(ULONG flags, NotificationFn callback, PVOID context, PVOID *cookie);
		constexpr ULONG kReasonLoaded = 1;

		VOID CALLBACK on_dll_notification(ULONG reason, const DllNotificationData *data, PVOID)
		{
			if (reason != kReasonLoaded || data == nullptr || data->BaseDllName == nullptr || data->BaseDllName->Buffer == nullptr)
				return;
			static constexpr wchar_t kName[] = L"_nvngx.dll";
			const size_t length = data->BaseDllName->Length / sizeof(wchar_t);
			if (length == std::size(kName) - 1 && _wcsnicmp(data->BaseDllName->Buffer, kName, length) == 0)
				redirect_exports(static_cast<HMODULE>(data->DllBase));
		}

		void report_preset(const ngx::Stats &stats)
		{
			const uint32_t preset = ngx::forced_preset();
			if (preset == ngx::kPresetDefault)
			{
				set_status(Feature::DlssPreset, State::Off, "off (DLSS uses the preset the game or driver picks)");
				return;
			}
			const std::string letter(1, ngx::preset_letter(preset));
			if (stats.preset_applications == 0)
			{
				if (g_redirect_failures.load() > 0)
					set_status(Feature::DlssPreset, State::Error, "could not hook NVIDIA's NGX DLL; preset " + letter + " cannot be forced");
				else if (g_fallback_mode)
					set_status(Feature::DlssPreset, State::Warning, "DLSS was set up before the addon loaded; restart the game to force preset " + letter);
				else
					set_status(Feature::DlssPreset, State::Working, "preset " + letter + " will be set when the game creates DLSS");
				return;
			}
			const std::string applied(1, ngx::preset_letter(static_cast<uint32_t>(g_preset_requested.load())));
			if (stats.last_preset_verified == 6)
				set_status(Feature::DlssPreset, State::Ok, "preset " + applied + " set for every DLSS mode, including DLAA" +
					(applied != letter ? " (preset " + letter + " applies the next time DLSS is created)" : std::string()));
			else
				set_status(Feature::DlssPreset, State::Warning, "preset " + applied + " written, but only " + std::to_string(stats.last_preset_verified) +
					" of 6 mode hints read back; NGX may ignore it");
		}

		void report()
		{
			const ngx::Stats stats = ngx::stats();
			report_preset(stats);
			const bool enabled = options().force_dlaa.load();
			if (stats.hooked_vtables > 0)
			{
				std::string text = enabled ? "DLAA (native resolution)" : "DLSS Quality (the game's render resolution)";
				if (stats.last_output_width != 0)
				{
					text += "; output " + std::to_string(stats.last_output_width) + "x" + std::to_string(stats.last_output_height) +
						", game asked for " + std::to_string(stats.last_render_width) + "x" + std::to_string(stats.last_render_height);
					if (enabled)
						text += ", rendering at native";
				}
				else if (enabled)
				{
					text += "; waiting for the game to set up DLSS (DLSS must be enabled in the game's menu)";
				}
				set_status(Feature::Dlaa, State::Ok, text);
			}
			else if (g_redirect_failures.load() > 0)
				set_status(Feature::Dlaa, State::Error, "could not hook NVIDIA's NGX DLL; DLAA cannot be forced");
			else if (g_fallback_mode && GetTickCount64() - g_fallback_since > 5 * 60 * 1000)
				set_status(Feature::Dlaa, State::Warning, "DLSS was set up before the addon loaded; restart the game to force DLAA");
			else if (g_redirected.load() || g_fallback_mode)
				set_status(Feature::Dlaa, State::Working, "waiting for the game to set up DLSS (DLSS must be enabled in the game's menu)");
			else
				set_status(Feature::Dlaa, State::Working, "waiting for NVIDIA's NGX library to load (NVIDIA GPU and DLSS on required)");
		}
	}

	void start()
	{
		if (g_started)
			return;
		g_started = true;

		const auto register_notification = win::get_proc<RegisterFn>(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
		if (register_notification == nullptr || register_notification(0, &on_dll_notification, nullptr, &g_notification_cookie) != 0)
			log(LogLevel::Error, "DLAA: LdrRegisterDllNotification is unavailable");

		// If the driver DLL is already there, its exports were resolved before we
		// could redirect them; use the fallback instead.
		if (GetModuleHandleW(L"_nvngx.dll") != nullptr)
		{
			g_fallback_mode = true;
			g_fallback_since = GetTickCount64();
			log(LogLevel::Info, "DLAA: NGX was loaded before the addon; attaching through a parameter block instead");
		}
		report();
	}

	void tick()
	{
		if (g_fallback_mode && ngx::stats().hooked_vtables == 0)
		{
			const ULONGLONG now = GetTickCount64();
			if (now - g_fallback_since < 5 * 60 * 1000 && now - g_fallback_last_try >= 2000)
			{
				g_fallback_last_try = now;
				// Allocating is harmless before NGX is initialised: it just fails.
				const HMODULE ngx_module = GetModuleHandleW(L"_nvngx.dll");
				static constexpr const char *kPairs[][2] = {
					{ "NVSDK_NGX_VULKAN_AllocateParameters", "NVSDK_NGX_VULKAN_DestroyParameters" },
					{ "NVSDK_NGX_D3D12_AllocateParameters", "NVSDK_NGX_D3D12_DestroyParameters" },
				};
				for (const auto &pair : kPairs)
				{
					const auto allocate = win::get_proc<ParamsFn>(ngx_module, pair[0]);
					const auto destroy = win::get_proc<DestroyFn>(ngx_module, pair[1]);
					void *parameters = nullptr;
					if (allocate && destroy && ngx::succeeded(allocate(&parameters)) && parameters)
					{
						on_parameters(parameters);
						destroy(parameters);
					}
				}
			}
		}
		report();
	}
}
