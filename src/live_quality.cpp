#include "live_quality.hpp"
#include "live_quality_game.hpp"
#include "options.hpp"
#include "quality_fields.hpp"
#include "script_hook.hpp"
#include "status.hpp"
#include <atomic>
#include <mutex>

namespace rdr2max::live_quality
{
	namespace
	{
		struct Request { bool optimized; quality::Values values; };
		Request latest{};
		std::mutex request_mutex;
		std::atomic<bool> pending{false};
		bool finishing_optimized = false; // owned by the Story Mode script thread
	}

	void submit(bool optimized, const std::string &xml)
	{
		Request request{optimized, {}};
		std::string field;
		if (!quality::from_xml(xml, request.values, field))
		{
			std::lock_guard<std::mutex> lock(request_mutex);
			pending = false;
			set_status(Feature::LiveQuality, State::Warning, "Cannot apply the profile live. Check the value of " + field + " in the graphics profile.");
			return;
		}
		std::lock_guard<std::mutex> lock(request_mutex);
		latest = request;
		if (script_hook::state() != script_hook::State::Registered)
			set_status(Feature::LiveQuality, State::Warning, "Waiting for Script Hook RDR2. Check the bundled ASI loader and ScriptHookRDR2.dll.");
		else
			set_status(Feature::LiveQuality, State::Working,
				std::string(optimized ? "Optimized" : "Max") + " selected. Waiting for the Story Mode script thread.");
		pending.store(true);
	}

	void script_tick()
	{
		if (quality::finishing_game_apply())
		{
			std::string detail;
			bool applied = false;
			if (!quality::finish_game_apply(detail, applied)) return;
			std::lock_guard<std::mutex> lock(request_mutex);
			if (!pending && finishing_optimized ==
				(options().graphics_preset.load() == static_cast<int>(GraphicsPreset::Optimized)))
				set_status(Feature::LiveQuality, applied ? State::Ok : State::Warning,
					std::string(finishing_optimized ? "Optimized" : "Max") + (applied ? " applied live. " : ": ") + detail);
		}
		if (!pending.load(std::memory_order_acquire)) return;
		Request request;
		{
			std::lock_guard<std::mutex> lock(request_mutex);
			if (!pending.exchange(false)) return;
			request = latest;
		}
		if (!options().keep_max_settings || request.optimized !=
			(options().graphics_preset.load() == static_cast<int>(GraphicsPreset::Optimized))) return;

		// Game APIs and settings transactions belong on the script thread.
		constexpr uint64_t network_game_in_progress = 0x10FAB35428CCC9D7;
		constexpr uint64_t network_session_started = 0x9DE624D2FC4B603F;
		if (script_hook::call<int>(network_game_in_progress) || script_hook::call<int>(network_session_started))
		{
			set_status(Feature::LiveQuality, State::Off, "Live graphics presets are available in Story Mode.");
			return;
		}
		std::string detail;
		finishing_optimized = request.optimized;
		const bool applied = quality::apply_game(request.values, detail);
		// A second click can arrive while RDR2 is rebuilding graphics resources.
		std::lock_guard<std::mutex> lock(request_mutex);
		if (pending || request.optimized !=
			(options().graphics_preset.load() == static_cast<int>(GraphicsPreset::Optimized))) return;
		set_status(Feature::LiveQuality, quality::finishing_game_apply() ? State::Working : (applied ? State::Ok : State::Warning),
			std::string(request.optimized ? "Optimized" : "Max") + (applied ? " applied live. " : ": ") + detail);
	}
}
