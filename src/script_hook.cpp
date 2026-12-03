#include "script_hook.hpp"
#include "status.hpp"
#include "win_util.hpp"
#include <atomic>

namespace rdr2max::script_hook
{
	namespace
	{
		constexpr wchar_t kModuleName[] = L"ScriptHookRDR2.dll";

		// Export names from Script Hook RDR2's SDK (main.h), MSVC-mangled.
		using ScriptRegisterFn = void (*)(HMODULE module, void (*script_main)());
		using ScriptWaitFn = void (*)(DWORD milliseconds);
		using NativeInitFn = void (*)(uint64_t hash);
		using NativePush64Fn = void (*)(uint64_t value);
		using NativeCallFn = uint64_t *(*)();
		using GetAllPedsFn = int (*)(int *array, int size);

		std::atomic<State> g_state { State::NotLoaded };
		ScriptWaitFn g_wait = nullptr;
		NativeInitFn g_init = nullptr;
		NativePush64Fn g_push = nullptr;
		NativeCallFn g_call = nullptr;
		std::atomic<GetAllPedsFn> g_get_all_peds { nullptr };

		struct Extra
		{
			std::atomic<void (*)()> script { nullptr };
			std::atomic<bool> registered { false };
		};
		Extra g_extra[kMaxExtraScripts];

		void register_extras(HMODULE module, HMODULE self)
		{
			const auto add_thread = win::get_proc<ScriptRegisterFn>(module, "?scriptRegisterAdditionalThread@@YAXPEAUHINSTANCE__@@P6AXXZ@Z");
			for (Extra &extra : g_extra)
			{
				void (*script)() = extra.script.load();
				if (script == nullptr)
					continue;
				if (add_thread == nullptr)
				{
					log(LogLevel::Error, "Script Hook RDR2 has no scriptRegisterAdditionalThread (unsupported version?): a gameplay script was not started");
					continue;
				}
				add_thread(self, script);
				extra.registered = true;
			}
		}
	}

	void add_script(void (*script)())
	{
		for (Extra &extra : g_extra)
		{
			void (*expected)() = nullptr;
			if (extra.script.load() == script || extra.script.compare_exchange_strong(expected, script))
				return;
		}
		log(LogLevel::Error, "script_hook::add_script: no free slot");
	}

	bool script_registered(void (*script)())
	{
		for (const Extra &extra : g_extra)
			if (extra.script.load() == script)
				return extra.registered.load();
		return false;
	}

	int get_all_peds(int *out, int capacity)
	{
		const GetAllPedsFn fn = g_get_all_peds.load();
		return fn != nullptr && out != nullptr && capacity > 0 ? fn(out, capacity) : 0;
	}

	void tick(HMODULE self, void (*script_main)())
	{
		if (g_state.load() != State::NotLoaded)
			return;
		// Never LoadLibrary it here: loading Script Hook after the game has
		// started froze the game at startup (1.5.1). The ASI loader loads it
		// at startup through RDR2MaxScriptHook.asi (tools/scripthook_asi.cpp).
		const HMODULE module = GetModuleHandleW(kModuleName);
		if (module == nullptr)
			return;
		const auto do_register = win::get_proc<ScriptRegisterFn>(module, "?scriptRegister@@YAXPEAUHINSTANCE__@@P6AXXZ@Z");
		g_wait = win::get_proc<ScriptWaitFn>(module, "?scriptWait@@YAXK@Z");
		g_init = win::get_proc<NativeInitFn>(module, "?nativeInit@@YAX_K@Z");
		g_push = win::get_proc<NativePush64Fn>(module, "?nativePush64@@YAX_K@Z");
		g_call = win::get_proc<NativeCallFn>(module, "?nativeCall@@YAPEA_KXZ");
		if (do_register == nullptr || g_wait == nullptr || g_init == nullptr || g_push == nullptr || g_call == nullptr || self == nullptr)
		{
			g_state = State::Failed;
			log(LogLevel::Error, "Quick Saves: ScriptHookRDR2.dll is loaded but does not have the expected functions (unsupported version?)");
			return;
		}
		g_get_all_peds = win::get_proc<GetAllPedsFn>(module, "?worldGetAllPeds@@YAHPEAHH@Z");
		do_register(self, script_main);
		register_extras(module, self);
		g_state = State::Registered;
		log(LogLevel::Info, "Quick Saves: connected to Script Hook RDR2");
	}

	State state() { return g_state.load(); }

	std::string state_text()
	{
		switch (g_state.load())
		{
		case State::Registered: return "connected to Script Hook RDR2";
		case State::Failed: return "Script Hook RDR2 is loaded but not usable (unsupported version)";
		default: return "Script Hook RDR2 is not loaded (needed for saving; the game folder needs ScriptHookRDR2.dll, dinput8.dll and RDR2MaxScriptHook.asi)";
		}
	}

	void wait(uint32_t milliseconds)
	{
		if (g_wait != nullptr)
			g_wait(milliseconds);
		else
			Sleep(milliseconds);
	}

	namespace detail
	{
		void init(uint64_t hash) { if (g_init) g_init(hash); }
		void push(uint64_t value) { if (g_push) g_push(value); }
		const uint64_t *call() { return g_call ? g_call() : nullptr; }
	}
}
