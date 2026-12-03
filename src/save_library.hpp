// The Quick Saves library: copies of RDR2 save files kept outside the game,
// each with a thumbnail and a small description, in two independently
// rotated lists (Quick Save and Auto Save).
//
// Ported from the owner's Death Stranding "Director's Cut QuickSaves" mod:
// F5 saves into a library you load from with thumbnails, an optional timed
// Auto Save, and "Keep last N" per list (Quick 100, Auto 15 by default).
// In RDR2 the game itself writes the save (Script Hook RDR2,
// quick_save.cpp); this module only manages the copies.
//
// Layout (root = %USERPROFILE%\Saved Games\RDR2Max QuickSaves):
//   <root>\quick\00000042\save.dat     the RDR2 save file, byte for byte
//   <root>\quick\00000042\thumb.raw    "RTHB", width, height (u32 LE), RGBA8
//   <root>\quick\00000042\entry.ini    key=value description (below)
// An entry is written into "<list>\.staging-<id>" and renamed into place,
// so a crash never leaves a half-written entry under a real id.
//
// Portable C++17 (std::filesystem), unit-tested on Linux.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace rdr2max::save_library
{
	enum class Kind { Quick, Auto };
	const char *kind_folder(Kind kind); // "quick" / "auto"
	const char *kind_label(Kind kind);  // "Quick Save" / "Auto Save"

	inline constexpr unsigned kDefaultKeepQuick = 100;
	inline constexpr unsigned kDefaultKeepAuto = 15;
	inline constexpr unsigned kMinKeep = 1;
	inline constexpr unsigned kMaxKeep = 100;

	// Integrity check for the stored save (FNV-1a 64; detects damage, not tampering).
	uint64_t checksum(const std::string &bytes);

	// RDR2 save header: a big-endian u32 4, then the save's title as
	// UTF-16LE (e.g. "(Autosave) Fundraiser (29.3%)"), zero-terminated.
	// Returns the title in UTF-8, or nullopt if `bytes` doesn't look like an
	// RDR2 save. Used to validate a file before it is stored or restored.
	std::optional<std::string> save_title(const std::string &bytes);

	// The title shown in the library. RDR2 writes every save made through its
	// save function as an autosave, so the header of a Quick Save also starts
	// with "(Autosave) ". Whether an entry is a Quick or Auto Save comes only
	// from Entry::kind (which list it is in), never from the game's title, so
	// that prefix is dropped for every entry (1.5.11).
	std::string library_title(const std::string &game_title);

	struct Thumbnail
	{
		uint32_t width = 0;
		uint32_t height = 0;
		std::vector<uint8_t> rgba; // width * height * 4, alpha 255 (made by thumbnail.hpp)
		bool valid() const { return width > 0 && height > 0 && rgba.size() == size_t(width) * height * 4; }
	};

	struct Entry
	{
		Kind kind = Kind::Quick;
		uint64_t id = 0;           // folder name, increasing per list
		int64_t created_unix = 0;  // seconds since 1970 (UTC)
		std::string title;         // from the save header
		uint64_t save_size = 0;
		uint64_t save_checksum = 0;
		std::filesystem::path folder;
		bool has_thumbnail = false;
		bool readable = true;      // entry.ini parsed and save.dat has the recorded size
		std::filesystem::path save_path() const { return folder / "save.dat"; }
		std::filesystem::path thumbnail_path() const { return folder / "thumb.raw"; }
	};

	struct AddResult
	{
		std::optional<Entry> entry;
		std::string error; // set when entry is empty
	};

	// Stores `save_bytes` (must pass save_title) with an optional thumbnail as
	// the newest entry of `kind`.
	AddResult add(const std::filesystem::path &root, Kind kind, const std::string &save_bytes, const Thumbnail *thumbnail, int64_t created_unix);

	// Newest first. Unreadable entries are listed with readable = false so the
	// UI can offer to remove them.
	std::vector<Entry> list(const std::filesystem::path &root, Kind kind);

	// Reads and verifies the stored save (size and checksum, header).
	std::optional<std::string> read_verified(const Entry &entry, std::string &error);

	std::optional<Thumbnail> read_thumbnail(const Entry &entry);

	// Removes one entry. Returns false with `error` set if it could not.
	bool remove(const Entry &entry, std::string &error);

	// How many entries keeping `keep` would remove (the oldest ones).
	size_t excess(const std::filesystem::path &root, Kind kind, unsigned keep);

	// Removes the oldest entries beyond `keep`. Returns how many were removed.
	size_t enforce_keep(const std::filesystem::path &root, Kind kind, unsigned keep, std::vector<std::string> &errors);

	// Deletes leftover ".staging-*" folders from an interrupted add.
	void clean_staging(const std::filesystem::path &root);
}
