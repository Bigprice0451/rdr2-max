// Putting a library save into one of RDR2's own save slots, safely.
//
// RDR2 keeps story saves in "Documents/Rockstar Games/Red Dead Redemption 2/
// Profiles/<8 hex digits>/SRDR30000" .. "SRDR30015" (two-digit slot number
// after "SRDR300"), each with a ".bak" copy the game makes. Slots 0-14 are manual
// saves, 15 is the autosave.
//
// The owner's rule: copying a save into a game slot must never lose an
// existing save. So place():
//  1. validates the save (RDR2 header) before touching anything;
//  2. prefers an empty manual slot (highest number first, keeping the low
//     ones for the owner); reuses the slot it filled last time if that slot
//     still holds exactly what it wrote; otherwise takes the oldest manual
//     slot;
//  3. backs up whatever is in that slot (main file and .bak) to
//     <library>\slot-backups\<time>-slotNN and checks the copies byte for
//     byte before going on;
//  4. writes through a temporary file and a rename, then reads it back;
//  5. records a journal (slot-journal.ini) so undo() can put back exactly
//     what was there before, as long as the game hasn't saved over it since.
//
// Portable C++17 (std::filesystem), unit-tested on Linux.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace rdr2max::save_slots
{
	inline constexpr int kFirstManualSlot = 0;
	inline constexpr int kLastManualSlot = 14;
	inline constexpr int kAutosaveSlot = 15;

	std::filesystem::path slot_path(const std::filesystem::path &profile, int slot); // ...\SRDR300NN
	std::filesystem::path backup_path(const std::filesystem::path &file);           // file + ".bak"

	// The profile folder under `profiles_root` whose newest SRDR3 file is the
	// most recent (the one in use). nullopt if there is none.
	std::optional<std::filesystem::path> active_profile(const std::filesystem::path &profiles_root);

	// The SRDR3 slot file in `profile` changed most recently, with its
	// modification time; used to find the file a save just wrote.
	struct SlotStamp
	{
		int slot = -1;
		std::filesystem::file_time_type time {};
		uintmax_t size = 0;
	};
	std::optional<SlotStamp> newest_slot(const std::filesystem::path &profile);

	// True when `newest` is the file a save started at `started` wrote.
	// `before` is the newest slot just before the save. RDR2 stamps its slot
	// files with whole seconds (SRDR30015 shows mtime ...000 ms), so a save
	// that finishes in the second it started has a time slightly *before*
	// `started`; a strict `time >= started` missed about every other save
	// (1.5.3: "the game saved, but no new save file appeared"). So the file
	// must differ from `before`, and may be up to kStampSlack older than start.
	inline constexpr std::chrono::seconds kStampSlack { 2 };

	// How long after the game reports a save finished we keep watching its
	// save folder for the new file. The game can queue a save and write it
	// well after it stops reporting it as pending: on 2026-12-02 an Auto Save
	// reported done at 19:17:11 and slot 15 was written at 19:18:24, 73 s
	// later, after the old 30 s wait had already reported "no new save file
	// appeared" (1.5.11). Three minutes covers that with room to spare.
	inline constexpr std::chrono::seconds kSaveFileWait { 180 };
	bool is_new_save(const std::optional<SlotStamp> &before, const SlotStamp &newest, std::filesystem::file_time_type started);

	struct PlaceResult
	{
		int slot = -1;
		bool replaced_existing = false;          // a save was moved aside (backed up)
		std::filesystem::path backup_folder;     // empty when the slot was empty
		std::string error;                       // set on failure; nothing changed then
		bool ok() const { return error.empty(); }
	};

	// `state_root` holds slot-journal.ini and slot-backups\. `stamp` names the
	// backup folder (e.g. "20261201-152233").
	PlaceResult place(const std::filesystem::path &profile, const std::filesystem::path &state_root, const std::string &save_bytes,
		const std::string &stamp);

	struct Journal
	{
		int slot = -1;
		uint64_t written_checksum = 0;
		std::string previous; // "empty", or the backup folder holding the original slot files
		std::string title;    // title of the save that was put there
	};
	std::optional<Journal> read_journal(const std::filesystem::path &state_root);

	// True when the slot still holds exactly what place() wrote.
	bool journal_slot_untouched(const std::filesystem::path &profile, const Journal &journal);

	// Puts back what the slot held before the last place() (or empties it if
	// it was empty). Refuses, changing nothing, if the game has saved into
	// that slot since. Returns an empty string on success.
	std::string undo(const std::filesystem::path &profile, const std::filesystem::path &state_root);
}
