// Optional bridge to Alexander Blade's Script Hook RDR2 (ScriptHookRDR2.dll,
// dev-c.com), used by Quick Saves to call the game's own script functions
// ("natives") on the game's script thread.
//
// Nothing is linked: the add-on uses ScriptHookRDR2.dll once it is in the
// process and resolves its exports by their (MSVC-mangled) names, so the
// add-on loads and runs normally without it; Quick Saves then says it's
// missing. The game loads Script Hook at startup through the ASI loader
// (dinput8.dll) and RDR2MaxScriptHook.asi; the add-on never loads it itself.
//
// Native calls are only valid inside the registered script function, which
// Script Hook runs as a fiber on the game's script thread (call wait() to
// give control back every frame). The game's native hashes are stable
// across updates (RDR3 natives are looked up by hash), which is what makes
// this update-proof as long as Script Hook supports the game build.
#pragma once

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

namespace rdr2max::script_hook
{
	enum class State { NotLoaded, Registered, Failed };

	// Worker thread: registers `script_main` with Script Hook once
	// ScriptHookRDR2.dll is in the process, then every function passed to
	// add_script() as an additional script thread of the same module.
	// `self` must be the add-on's own (pinned) module.
	void tick(HMODULE self, void (*script_main)());

	// Another script function with its own fiber (scriptRegisterAdditionalThread),
	// so it keeps running while the main script waits on a save (1.5.13,
	// perfect hunting). Call before the first tick(); at most kMaxExtraScripts.
	inline constexpr int kMaxExtraScripts = 4;
	void add_script(void (*script)());
	// True once Script Hook accepted that function.
	bool script_registered(void (*script)());

	// Script thread only: fills `out` with handles of the peds the game has
	// loaded; returns how many (0 without Script Hook).
	int get_all_peds(int *out, int capacity);
	State state();
	std::string state_text();

	// Script thread only.
	void wait(uint32_t milliseconds);

	namespace detail
	{
		void init(uint64_t hash);
		void push(uint64_t value);
		const uint64_t *call(); // nullptr if Script Hook isn't available

		template <typename T>
		uint64_t to_arg(T value)
		{
			static_assert(sizeof(T) <= sizeof(uint64_t) && std::is_trivially_copyable<T>::value, "native arguments are 64-bit slots");
			uint64_t slot = 0;
			std::memcpy(&slot, &value, sizeof(T)); // floats keep their bit pattern in the low 32 bits
			return slot;
		}
	}

	// Calls a native by hash with the given arguments (script thread only).
	// Returns R{} if Script Hook is not available.
	template <typename R = void, typename... Args>
	R call(uint64_t hash, Args... args)
	{
		detail::init(hash);
		(detail::push(detail::to_arg(args)), ...);
		const uint64_t *result = detail::call();
		if constexpr (std::is_void<R>::value)
			return;
		else
		{
			R value {};
			if (result != nullptr)
				std::memcpy(&value, result, sizeof(R));
			return value;
		}
	}
}
