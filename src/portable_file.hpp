// Whole-file read/write on std::filesystem paths, for the portable (unit
// tested) modules. The Windows-only code uses win_util.hpp instead.
#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace rdr2max::portable_file
{
	// nullopt if the file can't be opened or is larger than max_bytes.
	std::optional<std::string> read(const std::filesystem::path &path, size_t max_bytes);

	// Truncates and writes; true only if every byte was written and flushed.
	bool write(const std::filesystem::path &path, const std::string &bytes);

	// Writes `<path>.rdr2max-tmp`, reads it back, then renames it over `path`
	// (replacing it). The real name never holds a partial file. On failure the
	// temporary file is removed and `path` is unchanged.
	bool write_atomic(const std::filesystem::path &path, const std::string &bytes, std::string &error);
}
