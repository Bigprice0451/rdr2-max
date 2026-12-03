#include "portable_file.hpp"
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace rdr2max::portable_file
{
	std::optional<std::string> read(const fs::path &path, size_t max_bytes)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return std::nullopt;
		in.seekg(0, std::ios::end);
		const std::streamoff size = in.tellg();
		if (size < 0 || static_cast<uint64_t>(size) > max_bytes)
			return std::nullopt;
		in.seekg(0, std::ios::beg);
		std::string bytes(static_cast<size_t>(size), '\0');
		if (size > 0 && !in.read(&bytes[0], size))
			return std::nullopt;
		return bytes;
	}

	bool write(const fs::path &path, const std::string &bytes)
	{
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		if (!out)
			return false;
		out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
		out.flush();
		return static_cast<bool>(out);
	}

	bool write_atomic(const fs::path &path, const std::string &bytes, std::string &error)
	{
		fs::path temp = path;
		temp += ".rdr2max-tmp";
		std::error_code ec;
		if (!write(temp, bytes) || read(temp, bytes.size()) != bytes)
		{
			fs::remove(temp, ec);
			error = "could not write " + temp.u8string() + " (disk full or no write access?)";
			return false;
		}
		fs::rename(temp, path, ec); // replaces an existing file (MoveFileExW REPLACE_EXISTING in libstdc++ on Windows)
		std::error_code exists_ec;
		if (ec && fs::exists(path, exists_ec))
		{
			// Fallback for runtimes whose rename won't replace: remove, then
			// rename. Callers that care (save_slots) back the file up first.
			std::error_code removed;
			if (fs::remove(path, removed))
			{
				ec.clear();
				fs::rename(temp, path, ec);
			}
		}
		if (ec)
		{
			std::error_code ignored;
			fs::remove(temp, ignored);
			error = "could not move the new file into place: " + ec.message();
			return false;
		}
		return true;
	}
}
