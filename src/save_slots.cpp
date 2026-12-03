#include "save_slots.hpp"
#include "portable_file.hpp"
#include "save_library.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace rdr2max::save_slots
{
	namespace
	{
		constexpr size_t kMaxSaveBytes = 64 * 1024 * 1024;
		constexpr char kJournalName[] = "slot-journal.ini";
		constexpr char kBackupsFolder[] = "slot-backups";

		bool is_profile_name(const std::string &name)
		{
			if (name.size() != 8)
				return false;
			for (const char c : name)
				if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')))
					return false;
			return true;
		}

		// "SRDR30015" -> 15; anything else (".bak", other files) -> -1.
		int slot_of(const std::string &name)
		{
			if (name.size() != 9 || name.compare(0, 7, "SRDR300") != 0 || name[7] < '0' || name[7] > '9' || name[8] < '0' || name[8] > '9')
				return -1;
			const int slot = (name[7] - '0') * 10 + (name[8] - '0');
			return slot <= kAutosaveSlot ? slot : -1;
		}

		bool path_exists(const fs::path &path)
		{
			std::error_code ec;
			return fs::exists(path, ec);
		}

		std::optional<fs::file_time_type> write_time(const fs::path &path)
		{
			std::error_code ec;
			const auto time = fs::last_write_time(path, ec);
			return ec ? std::nullopt : std::optional<fs::file_time_type>(time);
		}

		std::string hex64(uint64_t value)
		{
			char text[20];
			std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
			return text;
		}

		std::optional<uint64_t> checksum_of(const fs::path &path)
		{
			const auto bytes = portable_file::read(path, kMaxSaveBytes);
			return bytes ? std::optional<uint64_t>(save_library::checksum(*bytes)) : std::nullopt;
		}

		// Copies `from` to `to` and checks the copy byte for byte.
		bool verified_copy(const fs::path &from, const fs::path &to)
		{
			const auto bytes = portable_file::read(from, kMaxSaveBytes);
			return bytes && portable_file::write(to, *bytes) && portable_file::read(to, kMaxSaveBytes) == bytes;
		}

		std::string write_journal(const fs::path &state_root, const Journal &journal)
		{
			std::ostringstream ini;
			ini << "slot=" << journal.slot << "\n"
				<< "written_checksum=" << hex64(journal.written_checksum) << "\n"
				<< "previous=" << journal.previous << "\n"
				<< "title=" << journal.title << "\n";
			std::string error;
			return portable_file::write_atomic(state_root / kJournalName, ini.str(), error) ? std::string() : error;
		}

		void remove_journal(const fs::path &state_root)
		{
			std::error_code ec;
			fs::remove(state_root / kJournalName, ec);
		}

		// The slot to write into; sets `reuse` when it's the slot we filled last time.
		int choose_slot(const fs::path &profile, const std::optional<Journal> &journal, bool &reuse)
		{
			reuse = false;
			if (journal && journal_slot_untouched(profile, *journal))
			{
				reuse = true;
				return journal->slot;
			}
			for (int slot = kLastManualSlot; slot >= kFirstManualSlot; --slot)
				if (!path_exists(slot_path(profile, slot)) && !path_exists(backup_path(slot_path(profile, slot))))
					return slot;
			// All manual slots are in use: take the oldest (it is backed up first).
			int oldest = -1;
			std::optional<fs::file_time_type> oldest_time;
			for (int slot = kFirstManualSlot; slot <= kLastManualSlot; ++slot)
			{
				const auto time = write_time(slot_path(profile, slot));
				if (time && (!oldest_time || *time < *oldest_time))
				{
					oldest = slot;
					oldest_time = time;
				}
			}
			return oldest;
		}
	}

	fs::path slot_path(const fs::path &profile, int slot)
	{
		char name[16];
		std::snprintf(name, sizeof(name), "SRDR300%02d", slot);
		return profile / name;
	}

	fs::path backup_path(const fs::path &file)
	{
		fs::path bak = file;
		bak += ".bak";
		return bak;
	}

	std::optional<fs::path> active_profile(const fs::path &profiles_root)
	{
		std::error_code ec;
		fs::directory_iterator it(profiles_root, ec);
		if (ec)
			return std::nullopt;
		std::optional<fs::path> best;
		std::optional<fs::file_time_type> best_time;
		for (const fs::directory_entry &child : it)
		{
			std::error_code child_ec;
			if (!child.is_directory(child_ec) || !is_profile_name(child.path().filename().u8string()))
				continue;
			if (const auto newest = newest_slot(child.path()); newest && (!best_time || newest->time > *best_time))
			{
				best = child.path();
				best_time = newest->time;
			}
		}
		return best;
	}

	std::optional<SlotStamp> newest_slot(const fs::path &profile)
	{
		std::error_code ec;
		fs::directory_iterator it(profile, ec);
		if (ec)
			return std::nullopt;
		std::optional<SlotStamp> newest;
		for (const fs::directory_entry &child : it)
		{
			const int slot = slot_of(child.path().filename().u8string());
			if (slot < 0)
				continue;
			std::error_code child_ec;
			const auto time = child.last_write_time(child_ec);
			const auto size = child.file_size(child_ec);
			if (child_ec)
				continue;
			if (!newest || time > newest->time)
				newest = SlotStamp { slot, time, size };
		}
		return newest;
	}

	bool is_new_save(const std::optional<SlotStamp> &before, const SlotStamp &newest, fs::file_time_type started)
	{
		if (newest.time < started - kStampSlack)
			return false;
		return !before || before->slot != newest.slot || before->time != newest.time || before->size != newest.size;
	}

	std::optional<Journal> read_journal(const fs::path &state_root)
	{
		const auto text = portable_file::read(state_root / kJournalName, 64 * 1024);
		if (!text)
			return std::nullopt;
		std::map<std::string, std::string> values;
		std::istringstream lines(*text);
		std::string line;
		while (std::getline(lines, line))
		{
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			const size_t eq = line.find('=');
			if (eq != std::string::npos)
				values[line.substr(0, eq)] = line.substr(eq + 1);
		}
		Journal journal;
		char *end = nullptr;
		journal.slot = static_cast<int>(std::strtol(values["slot"].c_str(), &end, 10));
		if (values["slot"].empty() || *end != '\0' || journal.slot < kFirstManualSlot || journal.slot > kLastManualSlot)
			return std::nullopt;
		journal.written_checksum = std::strtoull(values["written_checksum"].c_str(), &end, 16);
		if (values["written_checksum"].empty() || *end != '\0')
			return std::nullopt;
		journal.previous = values["previous"];
		journal.title = values["title"];
		if (journal.previous.empty())
			return std::nullopt;
		return journal;
	}

	bool journal_slot_untouched(const fs::path &profile, const Journal &journal)
	{
		const auto sum = checksum_of(slot_path(profile, journal.slot));
		return sum && *sum == journal.written_checksum;
	}

	PlaceResult place(const fs::path &profile, const fs::path &state_root, const std::string &save_bytes, const std::string &stamp)
	{
		PlaceResult result;
		const auto title = save_library::save_title(save_bytes);
		if (!title)
		{
			result.error = "the save failed validation (not an RDR2 save); nothing was changed";
			return result;
		}
		if (!path_exists(profile))
		{
			result.error = "RDR2's save folder was not found; nothing was changed";
			return result;
		}

		const std::optional<Journal> old_journal = read_journal(state_root);
		bool reuse = false;
		const int slot = choose_slot(profile, old_journal, reuse);
		if (slot < 0)
		{
			result.error = "no save slot could be chosen; nothing was changed";
			return result;
		}
		result.slot = slot;
		const fs::path target = slot_path(profile, slot);
		const fs::path target_bak = backup_path(target);

		// The journal keeps the slot's ORIGINAL contents. When we reuse our own
		// slot, what's there now is just an earlier library copy, so the old
		// "previous" still describes what to give back.
		Journal journal;
		journal.slot = slot;
		journal.written_checksum = save_library::checksum(save_bytes);
		journal.title = *title;
		if (reuse)
			journal.previous = old_journal->previous;
		else if (!path_exists(target) && !path_exists(target_bak))
			journal.previous = "empty";
		else
		{
			char folder_name[64];
			std::snprintf(folder_name, sizeof(folder_name), "%s-slot%02d", stamp.c_str(), slot);
			const fs::path backup_folder = state_root / kBackupsFolder / folder_name;
			std::error_code ec;
			fs::create_directories(backup_folder, ec);
			if (ec)
			{
				result.error = "could not create the backup folder (" + ec.message() + "); nothing was changed";
				return result;
			}
			for (const fs::path &file : { target, target_bak })
				if (path_exists(file) && !verified_copy(file, backup_folder / file.filename()))
				{
					result.error = "could not back up " + file.filename().u8string() + "; nothing was changed";
					return result;
				}
			journal.previous = backup_folder.u8string();
			result.replaced_existing = true;
			result.backup_folder = backup_folder;
		}

		// Journal first: if anything below fails half way, undo() still knows
		// where the original is.
		if (const std::string error = write_journal(state_root, journal); !error.empty())
		{
			result.error = "could not record the undo information (" + error + "); nothing was changed";
			return result;
		}

		std::string error;
		if (!portable_file::write_atomic(target, save_bytes, error))
		{
			// The slot is unchanged; keep the journal only if it was already
			// describing an earlier, still-valid placement.
			if (old_journal && reuse)
				write_journal(state_root, *old_journal);
			else
				remove_journal(state_root);
			result.error = error + "; the slot was not changed";
			return result;
		}
		// A stale .bak from the save we replaced would be the game's fallback
		// for this slot; it is in the backup folder, so drop it here.
		std::error_code ec;
		if (result.replaced_existing)
			fs::remove(target_bak, ec);
		if (portable_file::read(target, kMaxSaveBytes) != save_bytes)
		{
			result.error = "the save was written but did not read back correctly; press Undo to restore the slot";
			return result;
		}
		return result;
	}

	std::string undo(const fs::path &profile, const fs::path &state_root)
	{
		const auto journal = read_journal(state_root);
		if (!journal)
			return "there is nothing to undo";
		const fs::path target = slot_path(profile, journal->slot);
		if (path_exists(target) && !journal_slot_untouched(profile, *journal))
			return "the game has saved into slot " + std::to_string(journal->slot) + " since, so it was left alone";

		std::error_code ec;
		if (journal->previous == "empty")
		{
			fs::remove(target, ec);
			if (ec)
				return "could not remove the placed save: " + ec.message();
			fs::remove(backup_path(target), ec); // the game may have made one from our copy
			remove_journal(state_root);
			return {};
		}

		const fs::path backup_folder = fs::u8path(journal->previous);
		const fs::path saved_main = backup_folder / target.filename();
		const fs::path saved_bak = backup_folder / backup_path(target).filename();
		std::string error;
		if (path_exists(saved_main))
		{
			const auto bytes = portable_file::read(saved_main, kMaxSaveBytes);
			if (!bytes || !portable_file::write_atomic(target, *bytes, error))
				return "could not restore the original save: " + (error.empty() ? "backup unreadable" : error);
		}
		else
		{
			fs::remove(target, ec); // the original slot had only a .bak
		}
		if (path_exists(saved_bak))
		{
			const auto bytes = portable_file::read(saved_bak, kMaxSaveBytes);
			if (!bytes || !portable_file::write_atomic(backup_path(target), *bytes, error))
				return "restored the save, but not its .bak copy: " + error;
		}
		remove_journal(state_root);
		return {};
	}
}
