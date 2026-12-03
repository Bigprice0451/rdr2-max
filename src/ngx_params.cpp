#include "ngx_params.hpp"
#include <atomic>
#include <cstring>
#include <mutex>

namespace rdr2max::ngx
{
	namespace
	{
		// Different NGX entry points could hand out objects of different classes,
		// each with its own vtable, so a few are tracked. Entries are written once
		// under the mutex and published by bumping `g_count` with release order,
		// so the hot path can read them without locking.
		constexpr size_t kMaxVtables = 8;
		void **g_vtables[kMaxVtables] = {};
		GetUIFn g_originals[kMaxVtables] = {};
		std::atomic<size_t> g_count { 0 };
		std::mutex g_install_mutex;

		std::atomic<bool> g_force_dlaa { false };
		std::atomic<uint32_t> g_forced_preset { kPresetDefault };
		std::atomic<uint32_t> g_preset_applications { 0 };
		std::atomic<uint32_t> g_last_preset_verified { 0 };

		// One hint per quality mode (nvsdk_ngx_defs_dlss.h).
		constexpr const char *kPresetHints[] = {
			"DLSS.Hint.Render.Preset.DLAA",
			"DLSS.Hint.Render.Preset.Quality",
			"DLSS.Hint.Render.Preset.Balanced",
			"DLSS.Hint.Render.Preset.Performance",
			"DLSS.Hint.Render.Preset.UltraPerformance",
			"DLSS.Hint.Render.Preset.UltraQuality",
		};
		std::atomic<uint32_t> g_installed { 0 };
		std::atomic<uint32_t> g_overrides { 0 };
		std::atomic<uint32_t> g_render_w { 0 }, g_render_h { 0 }, g_output_w { 0 }, g_output_h { 0 };

		// Largest render target DLSS supports; anything above means we read garbage.
		constexpr unsigned int kMaxDimension = 16384;

		GetUIFn original_for(void *self)
		{
			if (self == nullptr)
				return nullptr;
			void **const vtable = *static_cast<void ***>(self);
			const size_t count = g_count.load(std::memory_order_acquire);
			for (size_t i = 0; i < count; ++i)
				if (g_vtables[i] == vtable)
					return g_originals[i];
			return nullptr;
		}

		enum class Axis { None, Width, Height };

		Axis render_size_axis(const char *name)
		{
			// GetUI is called for many names every frame. Every name we act on
			// starts with "Out" or "DLSS.Get.Dynamic.", so reject the rest with
			// a couple of byte compares before any full string compare.
			if (name[0] == 'O')
			{
				if (name[1] != 'u' || name[2] != 't')
					return Axis::None;
			}
			else if (name[0] != 'D' || std::strncmp(name, "DLSS.Get.Dynamic.", 17) != 0)
				return Axis::None;
			static constexpr const char *kWidthNames[] = { "OutWidth", "DLSS.Get.Dynamic.Max.Render.Width", "DLSS.Get.Dynamic.Min.Render.Width" };
			static constexpr const char *kHeightNames[] = { "OutHeight", "DLSS.Get.Dynamic.Max.Render.Height", "DLSS.Get.Dynamic.Min.Render.Height" };
			for (const char *candidate : kWidthNames)
				if (std::strcmp(name, candidate) == 0)
					return Axis::Width;
			for (const char *candidate : kHeightNames)
				if (std::strcmp(name, candidate) == 0)
					return Axis::Height;
			return Axis::None;
		}
	}

	uint32_t preset_from_letter(const char *text)
	{
		if (text == nullptr || text[0] == '\0' || text[1] != '\0')
			return kPresetInvalid;
		const char letter = (text[0] >= 'a' && text[0] <= 'z') ? static_cast<char>(text[0] - 'a' + 'A') : text[0];
		if (letter >= 'A' && letter <= 'F')
			return static_cast<uint32_t>(letter - 'A' + 1);
		if (letter == 'J' || letter == 'K')
			return static_cast<uint32_t>(letter - 'A' + 1);
		return kPresetInvalid;
	}

	char preset_letter(uint32_t preset)
	{
		return (preset >= 1 && preset <= 11) ? static_cast<char>('A' + preset - 1) : '-';
	}

	void set_forced_preset(uint32_t preset) { g_forced_preset.store(preset, std::memory_order_relaxed); }
	uint32_t forced_preset() { return g_forced_preset.load(std::memory_order_relaxed); }

	int apply_preset(void *param_object, uint32_t preset)
	{
		if (param_object == nullptr || preset == kPresetDefault || preset == kPresetInvalid)
			return 0;
		void **const vtable = *static_cast<void ***>(param_object);
		if (vtable == nullptr || vtable[kSlotSetUI] == nullptr || vtable[kSlotGetUI] == nullptr)
			return 0;

		const auto set = reinterpret_cast<SetUIFn>(vtable[kSlotSetUI]);
		const auto get = reinterpret_cast<GetUIFn>(vtable[kSlotGetUI]); // may be our hook; it passes these names through
		int verified = 0;
		for (const char *hint : kPresetHints)
		{
			set(param_object, hint, preset);
			unsigned int read_back = 0;
			if (succeeded(get(param_object, hint, &read_back)) && read_back == preset)
				++verified;
		}
		g_preset_applications.fetch_add(1, std::memory_order_relaxed);
		g_last_preset_verified.store(static_cast<uint32_t>(verified), std::memory_order_relaxed);
		return verified;
	}

	void set_force_dlaa(bool enabled) { g_force_dlaa.store(enabled, std::memory_order_relaxed); }
	bool force_dlaa() { return g_force_dlaa.load(std::memory_order_relaxed); }

	int32_t hooked_get_ui(void *self, const char *name, unsigned int *out_value)
	{
		const GetUIFn original = original_for(self);
		if (original == nullptr)
			return kResultFailBase; // unreachable: only registered vtables point here

		const int32_t result = original(self, name, out_value);
		if (!succeeded(result) || name == nullptr || out_value == nullptr || *out_value == 0)
			return result;

		const Axis axis = render_size_axis(name);
		if (axis == Axis::None)
			return result;

		unsigned int output = 0;
		const char *const output_name = (axis == Axis::Width) ? "Width" : "Height";
		if (!succeeded(original(self, output_name, &output)) || output == 0 || output > kMaxDimension)
			return result;

		if (std::strcmp(name, axis == Axis::Width ? "OutWidth" : "OutHeight") == 0)
		{
			(axis == Axis::Width ? g_render_w : g_render_h).store(*out_value, std::memory_order_relaxed);
			(axis == Axis::Width ? g_output_w : g_output_h).store(output, std::memory_order_relaxed);
		}

		// Only ever raise the render size up to the output size. A value already
		// above it would mean we misread the block, so leave it untouched.
		if (g_force_dlaa.load(std::memory_order_relaxed) && *out_value <= output)
		{
			if (*out_value != output)
				g_overrides.fetch_add(1, std::memory_order_relaxed);
			*out_value = output;
		}
		return result;
	}

	HookResult hook_parameter_object(void *param_object, WritePointerFn write_pointer)
	{
		if (param_object == nullptr || write_pointer == nullptr)
			return HookResult::Invalid;
		void **const vtable = *static_cast<void ***>(param_object);
		if (vtable == nullptr || vtable[kSlotGetUI] == nullptr)
			return HookResult::Invalid;

		// Lock-free fast path: the game asks for parameter blocks repeatedly,
		// and after the first one its class is already registered.
		if (original_for(param_object) != nullptr)
			return HookResult::AlreadyInstalled;

		const std::lock_guard<std::mutex> lock(g_install_mutex);

		const size_t count = g_count.load(std::memory_order_relaxed);
		for (size_t i = 0; i < count; ++i)
			if (g_vtables[i] == vtable)
				return HookResult::AlreadyInstalled;
		if (vtable[kSlotGetUI] == reinterpret_cast<void *>(&hooked_get_ui))
			return HookResult::AlreadyInstalled; // e.g. registry lost across a reload
		if (count == kMaxVtables)
			return HookResult::TooManyVtables;

		// Publish the original before the slot points at us, so the hook can
		// always find it.
		g_vtables[count] = vtable;
		g_originals[count] = reinterpret_cast<GetUIFn>(vtable[kSlotGetUI]);
		g_count.store(count + 1, std::memory_order_release);

		if (!write_pointer(&vtable[kSlotGetUI], reinterpret_cast<void *>(&hooked_get_ui)))
			return HookResult::WriteFailed; // entry stays registered but unused, harmless
		g_installed.fetch_add(1, std::memory_order_relaxed);
		return HookResult::Installed;
	}

	Stats stats()
	{
		return {
			g_installed.load(std::memory_order_relaxed),
			g_overrides.load(std::memory_order_relaxed),
			g_render_w.load(std::memory_order_relaxed),
			g_render_h.load(std::memory_order_relaxed),
			g_output_w.load(std::memory_order_relaxed),
			g_output_h.load(std::memory_order_relaxed),
			g_preset_applications.load(std::memory_order_relaxed),
			g_last_preset_verified.load(std::memory_order_relaxed),
		};
	}
}
