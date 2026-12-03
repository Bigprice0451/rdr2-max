// Quick Saves: the owner's Death Stranding "Director's Cut QuickSaves" mod,
// ported to RDR2 and driven entirely from the ReShade overlay.
//
//  - Quick Save keys (F5 by default, up to three) save the story at any
//    moment the game itself would allow it, and keep a copy, with a
//    thumbnail of the moment the key was pressed, in a library outside the
//    game ("Saved Games\RDR2Max QuickSaves").
//  - Auto Save (off by default) does the same every 1-60 minutes; when the
//    time comes during a cutscene, mission, combat, loading screen or menu
//    it waits until saving is allowed.
//  - "Keep last" per list (Quick 100, Auto 15) removes the oldest copies.
//  - Load puts a library save into one of the game's own save slots, safely
//    (save_slots.hpp: backup, verify, undo), as the most recent save.
//
// How the pieces run:
//  - The game writes the save itself: Script Hook RDR2 (script_hook.hpp)
//    runs script_main() on the game's script thread, which checks that
//    saving is allowed and calls the game's SAVEGAME_SAVE_SP.
//  - The worker thread (worker_tick) finds the file the game wrote, copies it
//    into the library with the thumbnail, and does every other file
//    operation (load, undo, remove, keep-last).
//  - The render thread (on_present) watches the keys and captures the
//    screen for thumbnails.
// Everything they share is behind one mutex in quick_save.cpp.
#pragma once

#include <windows.h>
#include "save_library.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace reshade::api { struct effect_runtime; }

namespace rdr2max::quick_save
{
	inline constexpr int kMaxKeys = 3;
	inline constexpr int kMinAutoMinutes = 1;
	inline constexpr int kMaxAutoMinutes = 60;

	// Once per process, from the add-on's startup. `self` is the pinned
	// add-on module (Script Hook registers scripts per module).
	void start(HMODULE self);
	void worker_tick();

	// Render thread, from reshade_present.
	void on_present(reshade::api::effect_runtime *runtime);
	// While the overlay is open or a key is being assigned, the keys do nothing.
	void set_keys_suspended(bool suspended);

	enum class Phase { Idle, Capturing, Saving, Copying };

	struct Journal // what Undo would put back
	{
		int slot = -1;
		std::string title;
		bool slot_untouched = false; // false once the game has saved over it
	};

	// Published once per refresh. The overlay holds this snapshot while drawing,
	// so the worker may replace it without copying every entry each frame.
	struct LibraryEntries
	{
		std::vector<save_library::Entry> quick;
		std::vector<save_library::Entry> autos;
	};

	struct View
	{
		bool hook_ready = false;      // Script Hook RDR2 connected
		std::string hook_text;
		bool profile_found = false;   // RDR2's save folder exists
		std::string library_path;     // UTF-8
		Phase phase = Phase::Idle;
		std::string blocked_reason;   // why saving isn't allowed right now ("" = allowed)
		std::string last_message;     // newest result, e.g. "Saved: ..." or "Not saved: in combat"
		bool last_ok = true;
		int64_t last_message_unix = 0;
		int64_t seconds_to_auto_save = -1; // -1 = auto save off or not connected; 0 = due (waiting)
		std::shared_ptr<const LibraryEntries> entries;
		std::optional<Journal> journal;
	};
	View view();

	// The on-screen notice for the latest save attempt (quick or auto), shown
	// as a toast while the game is played (quick_save_ui::draw_toast). A new
	// id means a new notice; id 0 means none yet.
	struct Notice
	{
		enum class Kind { Saving, Saved, NotSaved };
		uint64_t id = 0;
		Kind kind = Kind::Saving;
		std::string headline; // "Quick Save saved", "Auto Save not made", ...
		std::string detail;   // the save's title, or why it wasn't made
		ULONGLONG since = 0;  // GetTickCount64 when it was set
	};
	Notice notice();
	// How long each toast stays: "Saving..." until the result replaces it
	// (with a cap), results a few seconds, then a short fade.
	inline constexpr ULONGLONG kNoticeSavingMs = 75000;
	inline constexpr ULONGLONG kNoticeSavedMs = 4000;
	inline constexpr ULONGLONG kNoticeNotSavedMs = 6000;
	inline constexpr ULONGLONG kNoticeFadeMs = 600;
	inline ULONGLONG notice_lifetime(Notice::Kind kind)
	{
		return kind == Notice::Kind::Saving ? kNoticeSavingMs : kind == Notice::Kind::Saved ? kNoticeSavedMs : kNoticeNotSavedMs;
	}
	// Lock-free, for every frame: is a toast on screen now? (1.5.8: the toast
	// is drawn through ReShade's reshade_overlay event, which makes ReShade
	// build an ImGui frame every frame while registered; the add-on registers
	// it only while this is true.)
	bool notice_showing();

	// Requests; the work happens on the script or worker thread, and the
	// result shows up as View::last_message.
	void request_load(const save_library::Entry &entry);
	void request_undo_load();
	void request_remove(const save_library::Entry &entry);
	void request_enforce_keep(); // after a Keep-last value was lowered (and confirmed)
	void request_auto_timer_restart(); // after Auto Save was switched on or its interval changed

	// Thumbnails, read from disk by the worker for the overlay to upload.
	void request_thumbnail(const std::filesystem::path &entry_folder);
	std::vector<std::pair<std::filesystem::path, save_library::Thumbnail>> take_loaded_thumbnails();
}
