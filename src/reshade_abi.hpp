// Calls into ReShade's API objects (effect_runtime, device) without relying
// on this compiler's C++ ABI.
//
// ReShade is built with MSVC; this add-on can be built with MinGW, whose
// virtual-call and struct-return conventions differ. So instead of calling
// the virtual methods, these helpers read the function from the object's
// vtable slot and call it as a plain Windows x64 function with `this` as the
// first argument. Methods that return a struct use MSVC's rule for member
// functions: the caller passes a pointer for the result as the second
// argument. The slot numbers are checked against ReShade's own headers by
// tests/run_tests.sh (clang in MSVC ABI mode), like ngx_params.hpp.
//
// Only call these on the render thread, from a ReShade event or overlay
// callback, as ReShade requires.
#pragma once

#include <reshade_api.hpp>

namespace rdr2max::reshade_abi
{
	namespace api = reshade::api;

	// effect_runtime
	inline constexpr int kSlotRuntimeGetDevice = 3;
	inline constexpr int kSlotRuntimeGetBackBuffer = 5;
	inline constexpr int kSlotRuntimeGetCurrentBackBufferIndex = 7;
	inline constexpr int kSlotRuntimeCaptureScreenshot = 10;
	inline constexpr int kSlotRuntimeGetScreenshotSize = 11;
	// device
	inline constexpr int kSlotDeviceCreateResource = 8;
	inline constexpr int kSlotDeviceDestroyResource = 9;
	inline constexpr int kSlotDeviceGetResourceDesc = 10;
	inline constexpr int kSlotDeviceCreateResourceView = 11;
	inline constexpr int kSlotDeviceDestroyResourceView = 12;

	static_assert(sizeof(api::resource) == 8 && sizeof(api::resource_view) == 8, "handles are passed as 64-bit values");
	static_assert(sizeof(api::resource_desc) == 48 && sizeof(api::resource_view_desc) == 24, "layouts must match ReShade's (MSVC) build");

	namespace detail
	{
		template <typename Fn>
		Fn slot(const void *object, int index)
		{
			void *const *vtable = *static_cast<void *const *const *>(object);
			return reinterpret_cast<Fn>(vtable[index]);
		}
	}

	inline api::device *runtime_device(api::effect_runtime *runtime)
	{
		return detail::slot<api::device *(*)(void *)>(runtime, kSlotRuntimeGetDevice)(runtime);
	}

	inline api::resource runtime_current_back_buffer(api::effect_runtime *runtime)
	{
		const uint32_t index = detail::slot<uint32_t (*)(const void *)>(runtime, kSlotRuntimeGetCurrentBackBufferIndex)(runtime);
		api::resource result { 0 };
		detail::slot<void *(*)(void *, api::resource *, uint32_t)>(runtime, kSlotRuntimeGetBackBuffer)(runtime, &result, index);
		return result;
	}

	inline void runtime_screenshot_size(api::effect_runtime *runtime, uint32_t &width, uint32_t &height)
	{
		detail::slot<void (*)(const void *, uint32_t *, uint32_t *)>(runtime, kSlotRuntimeGetScreenshotSize)(runtime, &width, &height);
	}

	// `pixels` must hold width * height * (bytes per pixel of the back buffer format).
	inline bool runtime_capture_screenshot(api::effect_runtime *runtime, void *pixels)
	{
		return detail::slot<bool (*)(void *, void *)>(runtime, kSlotRuntimeCaptureScreenshot)(runtime, pixels);
	}

	inline api::resource_desc device_resource_desc(api::device *device, api::resource resource)
	{
		api::resource_desc result {};
		detail::slot<void *(*)(const void *, api::resource_desc *, uint64_t)>(device, kSlotDeviceGetResourceDesc)(device, &result, resource.handle);
		return result;
	}

	inline bool device_create_resource(api::device *device, const api::resource_desc &desc, const api::subresource_data *initial_data,
		api::resource_usage initial_state, api::resource &out)
	{
		return detail::slot<bool (*)(void *, const api::resource_desc *, const api::subresource_data *, api::resource_usage, api::resource *, void **)>(
			device, kSlotDeviceCreateResource)(device, &desc, initial_data, initial_state, &out, nullptr);
	}

	inline void device_destroy_resource(api::device *device, api::resource resource)
	{
		detail::slot<void (*)(void *, uint64_t)>(device, kSlotDeviceDestroyResource)(device, resource.handle);
	}

	inline bool device_create_resource_view(api::device *device, api::resource resource, api::resource_usage usage,
		const api::resource_view_desc &desc, api::resource_view &out)
	{
		return detail::slot<bool (*)(void *, uint64_t, api::resource_usage, const api::resource_view_desc *, api::resource_view *)>(
			device, kSlotDeviceCreateResourceView)(device, resource.handle, usage, &desc, &out);
	}

	inline void device_destroy_resource_view(api::device *device, api::resource_view view)
	{
		detail::slot<void (*)(void *, uint64_t)>(device, kSlotDeviceDestroyResourceView)(device, view.handle);
	}
}
