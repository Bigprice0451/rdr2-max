#include "quick_save.hpp"
#include "live_quality.hpp"
#include "options.hpp"
#include "portable_file.hpp"
#include "reshade_abi.hpp"
#include "save_slots.hpp"
#include "script_hook.hpp"
#include "status.hpp"
#include "thumbnail.hpp"
#include "win_util.hpp"

#include <algorithm>
#include <atomic>
#include <ctime>
#include <deque>
#include <mutex>
#include <set>
#include <utility>

namespace fs = std::filesystem;

namespace rdr2max::quick_save
{
	namespace
	{
		using save_library::Kind;
		using save_library::Thumbnail;

		// RDR3 native hashes (alloc8or's rdr3-nativedb). Natives are looked up
		// by these hashes, which do not change between game updates.
		namespace native
		{
			constexpr uint64_t SAVEGAME_SAVE_SP = 0x62C9EB51656D68CE;        // BOOL (Hash savegameType)
			constexpr uint64_t SAVEGAME_IS_SAVE_PENDING = 0x3CF46F55C6585590; // BOOL ()
			constexpr uint64_t SAVEGAME_HAS_SAVE_FAILED = 0x1431540BCA1A1BD2; // BOOL ()
			constexpr uint64_t PLAYER_ID = 0x217E9DC48139933D;               // Player ()
			constexpr uint64_t PLAYER_PED_ID = 0x096275889B8E0EE0;           // Ped ()
			constexpr uint64_t IS_PLAYER_PLAYING = 0xBFFB35986CAAE58C;       // BOOL (Player)
			constexpr uint64_t IS_PLAYER_DEAD = 0x2E9C3FCB6798F397;          // BOOL (Player)
			constexpr uint64_t IS_PLAYER_CONTROL_ON = 0x7964097FCE4C244B;    // BOOL (Player)
			constexpr uint64_t GET_PLAYER_WANTED_LEVEL = 0xABC532F9098BFD9D; // int (Player)
			constexpr uint64_t IS_PLAYER_BEING_ARRESTED = 0xC8183AE963C58374; // BOOL (Player, BOOL atArresting)
			constexpr uint64_t IS_PED_IN_COMBAT = 0x4859F1FC66A6278E;        // BOOL (Ped, Ped target; 0 = anyone)
			constexpr uint64_t NETWORK_IS_GAME_IN_PROGRESS = 0x10FAB35428CCC9D7; // BOOL ()
			constexpr uint64_t NETWORK_IS_SESSION_STARTED = 0x9DE624D2FC4B603F;  // BOOL ()
			constexpr uint64_t GET_IS_LOADING_SCREEN_ACTIVE = 0x71D4BF5890659B0C; // BOOL ()
			constexpr uint64_t IS_SCREEN_FADED_OUT = 0xF5472C80DF2FF847;     // BOOL ()
			constexpr uint64_t IS_PAUSE_MENU_ACTIVE = 0x535384D6067BA42E;    // BOOL ()
			constexpr uint64_t GET_MISSION_FLAG = 0xB15CD1CF58771DE1;        // BOOL ()

			// eSavegameType: the silent save the game makes at checkpoints.
			// SAVEGAMETYPE_DEFAULT would open the game's own save menu.
			constexpr uint32_t SAVEGAMETYPE_SP_AUTOSAVE = 0xF4AE69EC;
		}

		// The script runs on the game's script thread. While nothing is being
		// saved it wakes every kIdleWaitMs instead of every game frame (1.5.8),
		// and asks the game whether saving is allowed every
		// kBlockCheckIntervalMs (asked again at the moment of saving anyway).
		constexpr ULONGLONG kBlockCheckIntervalMs = 500;
		constexpr DWORD kIdleWaitMs = 50;
		constexpr ULONGLONG kSaveTimeoutMs = 60000;      // game save still pending -> give up
		constexpr ULONGLONG kCaptureTimeoutMs = 2000;    // auto save thumbnail; saves without one after this
		// No new save file appeared -> report (see save_slots::kSaveFileWait).
		constexpr ULONGLONG kCopyTimeoutMs = std::chrono::duration_cast<std::chrono::milliseconds>(save_slots::kSaveFileWait).count();
		constexpr ULONGLONG kFileSettleMs = 500;         // file unchanged this long -> the game is done writing
		constexpr size_t kMaxSaveBytes = 64 * 1024 * 1024;
		constexpr size_t kThumbnailsPerTick = 6;

		enum class Job { Load, Undo, Remove, EnforceKeep };
		struct PendingJob
		{
			Job job;
			save_library::Entry entry; // Load / Remove
		};

		// A save the game has finished; the worker copies it into the library.
		struct FinishedSave
		{
			Kind kind = Kind::Quick;
			std::optional<Thumbnail> thumbnail;
			fs::file_time_type started {};
			std::optional<save_slots::SlotStamp> before; // newest slot file before the save
			ULONGLONG finished_tick = 0;
			// Settling: the newest slot file as last seen.
			std::optional<save_slots::SlotStamp> seen;
			ULONGLONG seen_since = 0;
		};

		std::atomic<ULONGLONG> g_notice_until { 0 }; // GetTickCount64 when the toast ends
		std::mutex g_mutex;
		// --- guarded by g_mutex
		fs::path g_library;                 // empty until start() found Saved Games
		fs::path g_profiles_root;           // ...\Red Dead Redemption 2\Profiles
		HMODULE g_self = nullptr;
		Phase g_phase = Phase::Idle;
		ULONGLONG g_phase_since = 0;        // GetTickCount64 when g_phase last changed
		std::string g_blocked_reason = "waiting for the game";
		std::string g_last_message;
		bool g_last_ok = true;
		int64_t g_last_message_unix = 0;
		Notice g_notice;                    // the toast for the latest save attempt
		ULONGLONG g_auto_due_tick = 0;      // 0 = restart the timer
		bool g_quick_requested = false;     // a key was pressed: thumbnail below, script decides
		std::optional<Thumbnail> g_quick_thumbnail;
		// Atomic so the render thread can test it every frame without g_mutex;
		// still only changed under g_mutex.
		std::atomic<bool> g_capture_for_auto { false };    // script wants a thumbnail for an auto save
		std::optional<Thumbnail> g_auto_thumbnail;
		bool g_auto_thumbnail_ready = false;
		std::optional<FinishedSave> g_finished;
		std::deque<PendingJob> g_jobs;
		bool g_library_dirty = true;
		ULONGLONG g_next_library_refresh = 0;
		std::shared_ptr<const LibraryEntries> g_entries = std::make_shared<LibraryEntries>();
		std::optional<Journal> g_journal;
		bool g_profile_found = false;
		std::set<fs::path> g_thumbnail_requests;
		std::vector<std::pair<fs::path, Thumbnail>> g_loaded_thumbnails;
		// --- render thread only
		bool g_keys_suspended = false;
		bool g_key_down[kMaxKeys] = {};
		bool g_format_warned = false;

		int64_t now_unix() { return static_cast<int64_t>(std::time(nullptr)); }

		// Caller holds g_mutex.
		void set_phase_locked(Phase phase)
		{
			g_phase = phase;
			g_phase_since = GetTickCount64();
		}

		// Caller holds g_mutex.
		void set_message_locked(bool ok, const std::string &text)
		{
			g_last_message = text;
			g_last_ok = ok;
			g_last_message_unix = now_unix();
		}

		// Caller holds g_mutex.
		void set_notice_locked(Notice::Kind kind, std::string headline, std::string detail)
		{
			g_notice.id += 1;
			g_notice.kind = kind;
			g_notice.headline = std::move(headline);
			g_notice.detail = std::move(detail);
			g_notice.since = GetTickCount64();
			g_notice_until = g_notice.since + notice_lifetime(kind);
		}

		// Caller holds g_mutex. A save attempt that ended without a save:
		// both the overlay message and the toast.
		void save_refused_locked(const char *label, const std::string &why)
		{
			set_message_locked(false, std::string(label) + " not made: " + why);
			set_notice_locked(Notice::Kind::NotSaved, std::string(label) + " not made", why);
		}

		void report(bool ok, const std::string &text)
		{
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				set_message_locked(ok, text);
			}
			log(ok ? LogLevel::Info : LogLevel::Warning, "Quick Saves: " + text);
		}

		ULONGLONG auto_interval_ms()
		{
			const int minutes = std::clamp(options().auto_save_minutes.load(), kMinAutoMinutes, kMaxAutoMinutes);
			return static_cast<ULONGLONG>(minutes) * 60000;
		}

		std::string local_stamp()
		{
			SYSTEMTIME now {};
			GetLocalTime(&now);
			char text[32];
			std::snprintf(text, sizeof(text), "%04u%02u%02u-%02u%02u%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
			return text;
		}

		// ------------------------------------------------------------ script thread

		// Why the game shouldn't be saved right now, or "" when it can. Mirrors
		// the Death Stranding mod's rule (no saves in cutscenes or world
		// transitions) plus the states RDR2's own save refuses or would
		// make a bad save from.
		std::string blocked_reason()
		{
			using script_hook::call;
			if (call<int>(native::NETWORK_IS_GAME_IN_PROGRESS) || call<int>(native::NETWORK_IS_SESSION_STARTED))
				return "Red Dead Online (Quick Saves are story mode only)";
			if (call<int>(native::GET_IS_LOADING_SCREEN_ACTIVE))
				return "a loading screen is showing";
			if (call<int>(native::IS_SCREEN_FADED_OUT))
				return "the screen is faded out (scene change)";
			if (call<int>(native::IS_PAUSE_MENU_ACTIVE))
				return "the pause menu is open";
			const int player = call<int>(native::PLAYER_ID);
			if (!call<int>(native::IS_PLAYER_PLAYING, player) || call<int>(native::IS_PLAYER_DEAD, player))
				return "Arthur/John is not in play (dead or respawning)";
			if (!call<int>(native::IS_PLAYER_CONTROL_ON, player))
				return "a cutscene or scripted scene is playing";
			if (call<int>(native::GET_MISSION_FLAG))
				return "a mission is in progress";
			if (call<int>(native::GET_PLAYER_WANTED_LEVEL, player) > 0 || call<int>(native::IS_PLAYER_BEING_ARRESTED, player, 1))
				return "the law is after you";
			if (call<int>(native::IS_PED_IN_COMBAT, call<int>(native::PLAYER_PED_ID), 0))
				return "you are in combat";
			return {};
		}

		std::optional<fs::path> active_profile(); // below, with the worker code

		// Asks the game to save and waits (yielding every frame) until it's
		// done. On success the worker takes over to copy the file.
		void run_save(Kind kind, std::optional<Thumbnail> thumbnail)
		{
			const char *label = save_library::kind_label(kind);
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				set_phase_locked(Phase::Saving);
				set_notice_locked(Notice::Kind::Saving, label, "Saving...");
			}
			const auto profile_before = active_profile();
			const std::optional<save_slots::SlotStamp> before = profile_before ? save_slots::newest_slot(*profile_before) : std::nullopt;
			const fs::file_time_type started = fs::file_time_type::clock::now();
			std::string failure;
			if (!script_hook::call<int>(native::SAVEGAME_SAVE_SP, native::SAVEGAMETYPE_SP_AUTOSAVE))
				failure = "the game refused to save right now";
			else
			{
				const ULONGLONG deadline = GetTickCount64() + kSaveTimeoutMs;
				while (script_hook::call<int>(native::SAVEGAME_IS_SAVE_PENDING) && GetTickCount64() < deadline)
					script_hook::wait(0);
				if (script_hook::call<int>(native::SAVEGAME_IS_SAVE_PENDING))
					failure = "the game did not finish saving within 60 seconds";
				else if (script_hook::call<int>(native::SAVEGAME_HAS_SAVE_FAILED))
					failure = "the game reported that the save failed";
			}

			std::lock_guard<std::mutex> lock(g_mutex);
			// Any finished attempt restarts the auto-save interval, so a quick
			// save doesn't get an auto save straight after it.
			g_auto_due_tick = GetTickCount64() + auto_interval_ms();
			if (!failure.empty())
			{
				set_phase_locked(Phase::Idle);
				save_refused_locked(label, failure);
				log(LogLevel::Warning, "Quick Saves: " + g_last_message);
				return;
			}
			FinishedSave finished;
			finished.kind = kind;
			finished.thumbnail = std::move(thumbnail);
			finished.started = started;
			finished.before = before;
			finished.finished_tick = GetTickCount64();
			g_finished = std::move(finished);
			set_phase_locked(Phase::Copying);
		}

		// Auto save: the thumbnail is taken by the render thread at the next
		// frame, so it shows the moment of saving.
		std::optional<Thumbnail> capture_for_auto()
		{
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				set_phase_locked(Phase::Capturing);
				g_capture_for_auto = true;
				g_auto_thumbnail.reset();
				g_auto_thumbnail_ready = false;
			}
			const ULONGLONG deadline = GetTickCount64() + kCaptureTimeoutMs;
			for (;;)
			{
				{
					std::lock_guard<std::mutex> lock(g_mutex);
					if (g_auto_thumbnail_ready || GetTickCount64() >= deadline)
					{
						g_capture_for_auto = false;
						return std::move(g_auto_thumbnail);
					}
				}
				script_hook::wait(0);
			}
		}

		void script_main()
		{
			// Script Hook restarts script functions (e.g. when the game loads a
			// save), which can cut a save attempt short: don't stay stuck in it.
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				if (g_phase == Phase::Saving || g_phase == Phase::Capturing)
				{
					set_phase_locked(Phase::Idle);
					g_capture_for_auto = false;
				}
			}
			ULONGLONG next_check = 0;
			std::string reason = "waiting for the game";
			for (;;)
			{
				const ULONGLONG now = GetTickCount64();
				live_quality::script_tick();
				if (now >= next_check)
				{
					reason = blocked_reason();
					next_check = now + kBlockCheckIntervalMs;
					std::lock_guard<std::mutex> lock(g_mutex);
					g_blocked_reason = reason;
				}

				bool quick = false, auto_due = false;
				std::optional<Thumbnail> quick_thumbnail;
				{
					std::lock_guard<std::mutex> lock(g_mutex);
					if (g_auto_due_tick == 0)
						g_auto_due_tick = now + auto_interval_ms();
					if (g_phase == Phase::Idle && g_quick_requested)
					{
						quick = true;
						quick_thumbnail = std::move(g_quick_thumbnail);
						g_quick_thumbnail.reset();
						g_quick_requested = false;
					}
					auto_due = g_phase == Phase::Idle && options().auto_save.load() && now >= g_auto_due_tick;
				}

				if (quick)
				{
					// Checked again at the moment of saving, not 200 ms ago.
					reason = blocked_reason();
					if (reason.empty())
						run_save(Kind::Quick, std::move(quick_thumbnail));
					else
					{
						{
							std::lock_guard<std::mutex> lock(g_mutex);
							save_refused_locked("Quick Save", reason);
						}
						log(LogLevel::Warning, "Quick Saves: Quick Save not made: " + reason);
					}
				}
				else if (auto_due && reason.empty())
				{
					std::optional<Thumbnail> thumbnail = capture_for_auto();
					reason = blocked_reason();
					if (reason.empty())
						run_save(Kind::Auto, std::move(thumbnail));
					else
					{
						std::lock_guard<std::mutex> lock(g_mutex);
						set_phase_locked(Phase::Idle); // still due: saved as soon as it's allowed
					}
				}
				script_hook::wait(kIdleWaitMs);
			}
		}

		// ------------------------------------------------------------ worker thread

		std::optional<fs::path> active_profile()
		{
			fs::path root;
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				root = g_profiles_root;
			}
			return root.empty() ? std::nullopt : save_slots::active_profile(root);
		}

		// Called while g_phase == Copying: waits for the save file the game
		// just wrote to stop changing, then stores it in the library.
		void copy_finished_save()
		{
			FinishedSave finished;
			fs::path library;
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				if (!g_finished)
					return;
				finished = *g_finished;
				library = g_library;
			}
			const ULONGLONG now = GetTickCount64();
			auto give_up = [&](const std::string &why) {
				std::lock_guard<std::mutex> lock(g_mutex);
				g_finished.reset();
				set_phase_locked(Phase::Idle);
				save_refused_locked(save_library::kind_label(finished.kind), why);
				log(LogLevel::Warning, "Quick Saves: " + g_last_message);
			};

			const auto profile = active_profile();
			const auto newest = profile ? save_slots::newest_slot(*profile) : std::nullopt;
			const bool is_new = newest && save_slots::is_new_save(finished.before, *newest, finished.started);
			if (!is_new)
			{
				if (now - finished.finished_tick > kCopyTimeoutMs)
					give_up("the game accepted the save but wrote no save file within " + std::to_string(save_slots::kSaveFileWait.count() / 60) + " minutes");
				return;
			}
			// Settle: same file, size and time for kFileSettleMs.
			const bool same = finished.seen && finished.seen->slot == newest->slot && finished.seen->time == newest->time && finished.seen->size == newest->size;
			if (!same)
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				if (g_finished)
				{
					g_finished->seen = newest;
					g_finished->seen_since = now;
				}
				return;
			}
			if (now - finished.seen_since < kFileSettleMs)
				return;

			const fs::path file = save_slots::slot_path(*profile, newest->slot);
			const auto bytes = portable_file::read(file, kMaxSaveBytes);
			if (!bytes)
			{
				if (now - finished.finished_tick > kCopyTimeoutMs)
					give_up("could not read the new save file " + file.u8string());
				return; // the game may still hold it; try again next tick
			}
			const save_library::AddResult added = save_library::add(library, finished.kind, *bytes,
				finished.thumbnail ? &*finished.thumbnail : nullptr, now_unix());
			if (!added.entry)
			{
				give_up("the game saved, but the copy failed: " + added.error);
				return;
			}
			const unsigned keep = static_cast<unsigned>(finished.kind == Kind::Quick ? options().keep_quick.load() : options().keep_auto.load());
			std::vector<std::string> errors;
			save_library::enforce_keep(library, finished.kind, std::clamp(keep, save_library::kMinKeep, save_library::kMaxKeep), errors);
			for (const std::string &error : errors)
				log(LogLevel::Warning, "Quick Saves: could not remove an old copy: " + error);

			std::lock_guard<std::mutex> lock(g_mutex);
			g_finished.reset();
			set_phase_locked(Phase::Idle);
			g_library_dirty = true;
			set_message_locked(true, std::string("Saved: ") + added.entry->title);
			set_notice_locked(Notice::Kind::Saved, std::string(save_library::kind_label(finished.kind)) + " saved", added.entry->title);
			log(LogLevel::Info, std::string("Quick Saves: ") + save_library::kind_label(finished.kind) + " saved: " + added.entry->title +
				" (from slot " + std::to_string(newest->slot) + ")");
		}

		void run_job(const PendingJob &job, const fs::path &library)
		{
			switch (job.job)
			{
			case Job::Load:
			{
				const auto profile = active_profile();
				if (!profile)
				{
					report(false, "Not loaded: RDR2's save folder (Documents\\Rockstar Games\\Red Dead Redemption 2\\Profiles) was not found");
					return;
				}
				std::string error;
				const auto bytes = save_library::read_verified(job.entry, error);
				if (!bytes)
				{
					report(false, "Not loaded: " + error);
					return;
				}
				const save_slots::PlaceResult placed = save_slots::place(*profile, library, *bytes, local_stamp());
				if (!placed.ok())
				{
					report(false, "Not loaded: " + placed.error);
					return;
				}
				report(true, "\"" + job.entry.title + "\" is now your most recent save (" + save_slots::slot_path(*profile, placed.slot).filename().u8string() + ")" +
					(placed.replaced_existing ? "; the save that was there is backed up (Undo puts it back)." : "."));
				return;
			}
			case Job::Undo:
			{
				const auto profile = active_profile();
				const std::string error = profile ? save_slots::undo(*profile, library) : std::string("RDR2's save folder was not found");
				if (error.empty())
					report(true, "Undone: the game slot holds what it had before.");
				else
					report(false, "Undo not done: " + error);
				return;
			}
			case Job::Remove:
			{
				std::string error;
				if (save_library::remove(job.entry, error))
					report(true, "Removed from the library: " + job.entry.title);
				else
					report(false, "Could not remove " + job.entry.title + ": " + error);
				return;
			}
			case Job::EnforceKeep:
			{
				std::vector<std::string> errors;
				size_t removed = 0;
				removed += save_library::enforce_keep(library, Kind::Quick, static_cast<unsigned>(std::clamp(options().keep_quick.load(), 1, 100)), errors);
				removed += save_library::enforce_keep(library, Kind::Auto, static_cast<unsigned>(std::clamp(options().keep_auto.load(), 1, 100)), errors);
				for (const std::string &error : errors)
					log(LogLevel::Warning, "Quick Saves: could not remove an old copy: " + error);
				if (removed > 0)
					report(errors.empty(), "Removed the " + std::to_string(removed) + " oldest cop" + (removed == 1 ? "y" : "ies") + " beyond Keep last");
				return;
			}
			}
		}

		void refresh_library(const fs::path &library, const std::optional<fs::path> &profile)
		{
			auto entries = std::make_shared<LibraryEntries>();
			entries->quick = save_library::list(library, Kind::Quick);
			entries->autos = save_library::list(library, Kind::Auto);
			std::optional<Journal> journal;
			if (const auto record = save_slots::read_journal(library))
				journal = Journal { record->slot, save_library::library_title(record->title), profile && save_slots::journal_slot_untouched(*profile, *record) };
			std::lock_guard<std::mutex> lock(g_mutex);
			g_entries = std::move(entries);
			g_journal = std::move(journal);
		}

		void load_requested_thumbnails()
		{
			std::vector<fs::path> wanted;
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				while (!g_thumbnail_requests.empty() && wanted.size() < kThumbnailsPerTick)
				{
					wanted.push_back(*g_thumbnail_requests.begin());
					g_thumbnail_requests.erase(g_thumbnail_requests.begin());
				}
			}
			for (const fs::path &folder : wanted)
			{
				save_library::Entry entry;
				entry.folder = folder;
				Thumbnail thumbnail = save_library::read_thumbnail(entry).value_or(Thumbnail {});
				// An empty thumbnail is still handed over, so the overlay stops asking.
				std::lock_guard<std::mutex> lock(g_mutex);
				g_loaded_thumbnails.emplace_back(folder, std::move(thumbnail));
			}
		}

		void update_status()
		{
			bool profile_found;
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				profile_found = g_profile_found;
			}
			switch (script_hook::state())
			{
			case script_hook::State::Registered:
				if (!profile_found)
					set_status(Feature::QuickSaves, State::Warning, "RDR2's save folder was not found (Documents\\Rockstar Games\\Red Dead Redemption 2\\Profiles)");
				else
					set_status(Feature::QuickSaves, State::Ok, "ready (saving through Script Hook RDR2)");
				break;
			case script_hook::State::Failed:
				set_status(Feature::QuickSaves, State::Error, script_hook::state_text());
				break;
			default:
				set_status(Feature::QuickSaves, State::Warning,
					"Script Hook RDR2 is not loaded, so saving is off (the game folder needs ScriptHookRDR2.dll, dinput8.dll and RDR2MaxScriptHook.asi); the library and Load still work");
				break;
			}
		}
	}

	void start(HMODULE self)
	{
		const auto saved_games = win::saved_games();
		const auto documents = win::known_folder_documents();
		std::lock_guard<std::mutex> lock(g_mutex);
		g_self = self;
		if (saved_games)
			g_library = fs::path(*saved_games) / L"RDR2Max QuickSaves";
		if (documents)
			g_profiles_root = fs::path(*documents) / L"Rockstar Games" / L"Red Dead Redemption 2" / L"Profiles";
		if (g_library.empty())
			log(LogLevel::Error, "Quick Saves: the Saved Games folder was not found; Quick Saves are off");
		else
		{
			std::error_code ec;
			fs::create_directories(g_library, ec);
			save_library::clean_staging(g_library);
		}
	}

	void worker_tick()
	{
		fs::path library;
		HMODULE self;
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			library = g_library;
			self = g_self;
		}
		if (library.empty())
		{
			set_status(Feature::QuickSaves, State::Error, "the Saved Games folder was not found");
			return;
		}
		script_hook::tick(self, &script_main);

		Phase phase;
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			phase = g_phase;
		}
		if (phase == Phase::Copying)
			copy_finished_save();
		else if (phase == Phase::Saving || phase == Phase::Capturing)
		{
			// The script stopped mid-save without being restarted (e.g. back
			// at the main menu): free up Load/Undo instead of waiting forever.
			std::lock_guard<std::mutex> lock(g_mutex);
			if (GetTickCount64() - g_phase_since > kSaveTimeoutMs + kCaptureTimeoutMs + 10000)
			{
				set_phase_locked(Phase::Idle);
				g_capture_for_auto = false;
				set_message_locked(false, "The save attempt was interrupted by the game (no save was copied)");
				set_notice_locked(Notice::Kind::NotSaved, "Save not made", "the game interrupted the save");
			}
		}

		// Load/Undo/Remove wait while the game is saving, so a slot is never
		// written while the game writes one.
		for (;;)
		{
			std::optional<PendingJob> job;
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				if (g_jobs.empty() || g_phase != Phase::Idle)
					break;
				job = std::move(g_jobs.front());
				g_jobs.pop_front();
			}
			run_job(*job, library);
			std::lock_guard<std::mutex> lock(g_mutex);
			g_library_dirty = true;
		}

		constexpr ULONGLONG refresh_interval_ms = 5000;
		const ULONGLONG now = GetTickCount64();
		bool dirty;
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			dirty = g_library_dirty;
			g_library_dirty = false;
			if (dirty)
				g_next_library_refresh = now + refresh_interval_ms;
		}
		// The status report needs to know whether the game has a profile even
		// while the library is closed. Only its visible tab and save jobs need
		// the entries and the checksum of the manual slot recorded for Undo.
		static ULONGLONG next_profile_check = 0;
		if (dirty || now >= next_profile_check)
		{
			const auto profile = active_profile();
			if (dirty)
				refresh_library(library, profile);
			std::lock_guard<std::mutex> lock(g_mutex);
			g_profile_found = profile.has_value();
			next_profile_check = now + refresh_interval_ms;
		}
		load_requested_thumbnails();
		update_status();
	}

	// ---------------------------------------------------------------- render thread

	namespace
	{
		std::optional<thumbnail::PixelFormat> pixel_format(reshade::api::format back_buffer_format)
		{
			using reshade::api::format;
			switch (reshade::api::format_to_default_typed(back_buffer_format, 0))
			{
			case format::r8g8b8a8_unorm:
			case format::r8g8b8x8_unorm: return thumbnail::PixelFormat::Rgba8;
			case format::b8g8r8a8_unorm:
			case format::b8g8r8x8_unorm: return thumbnail::PixelFormat::Bgra8;
			// 10-bit back buffers are assumed to be HDR10 (BT.2020 + PQ): RDR2
			// only uses one with HDR on. An SDR 10-bit image would come out
			// slightly dark, never wrong otherwise.
			case format::r10g10b10a2_unorm: return thumbnail::PixelFormat::Rgb10a2;
			case format::b10g10r10a2_unorm: return thumbnail::PixelFormat::Bgr10a2;
			case format::r16g16b16a16_float: return thumbnail::PixelFormat::Rgba16f;
			default: return std::nullopt;
			}
		}

		// One screen capture (stalls the GPU for a frame, like a ReShade
		// screenshot), scaled down to a thumbnail.
		std::optional<Thumbnail> capture_thumbnail(reshade::api::effect_runtime *runtime)
		{
			reshade::api::device *const device = reshade_abi::runtime_device(runtime);
			const reshade::api::resource back_buffer = reshade_abi::runtime_current_back_buffer(runtime);
			if (device == nullptr || back_buffer.handle == 0)
				return std::nullopt;
			const reshade::api::format format = reshade_abi::device_resource_desc(device, back_buffer).texture.format;
			const auto pixel = pixel_format(format);
			if (!pixel)
			{
				if (!g_format_warned)
					log(LogLevel::Warning, "Quick Saves: no thumbnails for this screen format (" + std::to_string(static_cast<uint32_t>(format)) + ")");
				g_format_warned = true;
				return std::nullopt;
			}
			uint32_t width = 0, height = 0;
			reshade_abi::runtime_screenshot_size(runtime, width, height);
			if (width == 0 || height == 0 || width > 16384 || height > 16384)
				return std::nullopt;
			std::vector<uint8_t> pixels(size_t(width) * height * thumbnail::bytes_per_pixel(*pixel));
			if (!reshade_abi::runtime_capture_screenshot(runtime, pixels.data()))
				return std::nullopt;
			Thumbnail made = thumbnail::make(pixels.data(), width, height, *pixel);
			return made.valid() ? std::optional<Thumbnail>(std::move(made)) : std::nullopt;
		}

		bool game_has_focus()
		{
			DWORD pid = 0;
			GetWindowThreadProcessId(GetForegroundWindow(), &pid);
			return pid == GetCurrentProcessId();
		}
	}

	void set_keys_suspended(bool suspended)
	{
		g_keys_suspended = suspended;
	}

	void on_present(reshade::api::effect_runtime *runtime)
	{
		// Keys: each assigned key works on its own (pressed = went down this frame).
		// Per frame this is one GetAsyncKeyState per assigned key and nothing
		// else; the focus check runs only on the frame a key goes down.
		bool went_down = false;
		for (int i = 0; i < kMaxKeys; ++i)
		{
			const int vk = options().quick_save_keys[i].load(std::memory_order_relaxed);
			const bool down = vk > 0 && vk < 256 && (GetAsyncKeyState(vk) & 0x8000) != 0;
			if (down && !g_key_down[i])
				went_down = true;
			g_key_down[i] = down;
		}
		const bool pressed = went_down && !g_keys_suspended && game_has_focus();

		bool capture_auto = false;
		if (g_capture_for_auto.load(std::memory_order_relaxed)) // a few frames every Auto Save
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			capture_auto = g_capture_for_auto && !g_auto_thumbnail_ready;
		}
		if (capture_auto)
		{
			std::optional<Thumbnail> thumbnail = capture_thumbnail(runtime);
			std::lock_guard<std::mutex> lock(g_mutex);
			g_auto_thumbnail = std::move(thumbnail);
			g_auto_thumbnail_ready = true;
		}

		if (!pressed)
			return;
		if (script_hook::state() != script_hook::State::Registered)
		{
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				save_refused_locked("Quick Save", script_hook::state_text());
			}
			log(LogLevel::Warning, "Quick Saves: Quick Save not made: " + script_hook::state_text());
			return;
		}
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			if (g_phase != Phase::Idle || g_quick_requested)
			{
				save_refused_locked("Quick Save", "the previous save is still being made");
				return;
			}
			if (!g_blocked_reason.empty())
			{
				// Known to be blocked: answer right away, without the capture hitch.
				save_refused_locked("Quick Save", g_blocked_reason);
				return;
			}
		}
		// The thumbnail is this frame: the moment the key was pressed.
		std::optional<Thumbnail> thumbnail = capture_thumbnail(runtime);
		std::lock_guard<std::mutex> lock(g_mutex);
		g_quick_thumbnail = std::move(thumbnail);
		g_quick_requested = true;
	}

	// ---------------------------------------------------------------- overlay API

	bool notice_showing()
	{
		return GetTickCount64() < g_notice_until.load(std::memory_order_relaxed);
	}

	Notice notice()
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		return g_notice;
	}

	View view()
	{
		View v;
		v.hook_ready = script_hook::state() == script_hook::State::Registered;
		v.hook_text = script_hook::state_text();
		std::lock_guard<std::mutex> lock(g_mutex);
		v.profile_found = g_profile_found;
		v.library_path = g_library.u8string();
		v.phase = g_phase;
		v.blocked_reason = v.hook_ready ? g_blocked_reason : std::string();
		v.last_message = g_last_message;
		v.last_ok = g_last_ok;
		v.last_message_unix = g_last_message_unix;
		if (v.hook_ready && options().auto_save.load() && g_auto_due_tick != 0)
		{
			const ULONGLONG now = GetTickCount64();
			v.seconds_to_auto_save = g_auto_due_tick > now ? static_cast<int64_t>((g_auto_due_tick - now + 999) / 1000) : 0;
		}
		if (GetTickCount64() >= g_next_library_refresh)
			g_library_dirty = true;
		v.entries = g_entries;
		v.journal = g_journal;
		return v;
	}

	void request_load(const save_library::Entry &entry)
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_jobs.push_back({ Job::Load, entry });
	}

	void request_undo_load()
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_jobs.push_back({ Job::Undo, {} });
	}

	void request_remove(const save_library::Entry &entry)
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_jobs.push_back({ Job::Remove, entry });
	}

	void request_enforce_keep()
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_jobs.push_back({ Job::EnforceKeep, {} });
	}

	void request_auto_timer_restart()
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_auto_due_tick = 0; // the script restarts it from now
	}

	void request_thumbnail(const fs::path &entry_folder)
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_thumbnail_requests.insert(entry_folder);
	}

	std::vector<std::pair<fs::path, Thumbnail>> take_loaded_thumbnails()
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		return std::exchange(g_loaded_thumbnails, {});
	}
}
