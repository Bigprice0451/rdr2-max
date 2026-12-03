#include "save_library.hpp"
#include "portable_file.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace rdr2max::save_library
{
	namespace
	{
		constexpr char kThumbMagic[4] = { 'R', 'T', 'H', 'B' };
		constexpr size_t kMaxSaveBytes = 64 * 1024 * 1024;   // real saves are ~750 KB
		constexpr uint32_t kMaxThumbSide = 4096;
		constexpr size_t kMaxTitleChars = 256;

		void put_u32(std::string &out, uint32_t value)
		{
			for (int i = 0; i < 4; ++i)
				out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
		}

		uint32_t get_u32(const std::string &in, size_t at)
		{
			uint32_t value = 0;
			for (int i = 0; i < 4; ++i)
				value |= static_cast<uint32_t>(static_cast<uint8_t>(in[at + i])) << (8 * i);
			return value;
		}

		std::string id_text(uint64_t id)
		{
			char text[24];
			std::snprintf(text, sizeof(text), "%08llu", static_cast<unsigned long long>(id));
			return text;
		}

		std::optional<uint64_t> parse_id(const std::string &name)
		{
			if (name.empty() || name.size() > 18)
				return std::nullopt;
			uint64_t id = 0;
			for (const char c : name)
			{
				if (c < '0' || c > '9')
					return std::nullopt;
				id = id * 10 + static_cast<uint64_t>(c - '0');
			}
			return id;
		}

		// Single-line values only: titles come from the save, so strip line breaks.
		std::string one_line(std::string text)
		{
			for (char &c : text)
				if (c == '\r' || c == '\n')
					c = ' ';
			return text;
		}

		std::map<std::string, std::string> parse_ini(const std::string &text)
		{
			std::map<std::string, std::string> values;
			std::istringstream lines(text);
			std::string line;
			while (std::getline(lines, line))
			{
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				const size_t eq = line.find('=');
				if (eq == std::string::npos || eq == 0)
					continue;
				values[line.substr(0, eq)] = line.substr(eq + 1);
			}
			return values;
		}

		bool parse_u64(const std::string &text, uint64_t &out, int base = 10)
		{
			if (text.empty())
				return false;
			char *end = nullptr;
			errno = 0;
			const unsigned long long value = std::strtoull(text.c_str(), &end, base);
			if (errno != 0 || end == nullptr || *end != '\0')
				return false;
			out = value;
			return true;
		}

		std::string to_utf8(uint32_t code_point)
		{
			std::string out;
			if (code_point < 0x80)
				out.push_back(static_cast<char>(code_point));
			else if (code_point < 0x800)
			{
				out.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
				out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
			}
			else if (code_point < 0x10000)
			{
				out.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
				out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
			}
			else
			{
				out.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
				out.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
			}
			return out;
		}

		std::optional<Entry> load_entry(const fs::path &folder, Kind kind, uint64_t id)
		{
			Entry entry;
			entry.kind = kind;
			entry.id = id;
			entry.folder = folder;
			std::error_code ec;
			entry.has_thumbnail = fs::is_regular_file(folder / "thumb.raw", ec);

			const auto ini = portable_file::read(folder / "entry.ini", 64 * 1024);
			if (!ini)
			{
				entry.readable = false;
				return entry;
			}
			const auto values = parse_ini(*ini);
			auto get = [&](const char *key) { const auto it = values.find(key); return it == values.end() ? std::string() : it->second; };
			uint64_t created = 0;
			entry.readable = parse_u64(get("size"), entry.save_size) && parse_u64(get("checksum"), entry.save_checksum, 16) &&
				parse_u64(get("created"), created);
			entry.created_unix = static_cast<int64_t>(created);
			entry.title = library_title(get("title"));
			const uint64_t on_disk = fs::is_regular_file(entry.save_path(), ec) ? static_cast<uint64_t>(fs::file_size(entry.save_path(), ec)) : 0;
			if (ec || on_disk != entry.save_size || entry.save_size == 0)
				entry.readable = false;
			return entry;
		}
	}

	const char *kind_folder(Kind kind) { return kind == Kind::Quick ? "quick" : "auto"; }
	const char *kind_label(Kind kind) { return kind == Kind::Quick ? "Quick Save" : "Auto Save"; }

	uint64_t checksum(const std::string &bytes)
	{
		uint64_t hash = 1469598103934665603ull;
		for (const char c : bytes)
		{
			hash ^= static_cast<uint8_t>(c);
			hash *= 1099511628211ull;
		}
		return hash;
	}

	std::string library_title(const std::string &game_title)
	{
		static constexpr char kPrefix[] = "(autosave)";
		constexpr size_t kPrefixLength = sizeof(kPrefix) - 1;
		if (game_title.size() <= kPrefixLength)
			return game_title;
		for (size_t i = 0; i < kPrefixLength; ++i)
		{
			const char c = game_title[i];
			const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
			if (lower != kPrefix[i])
				return game_title;
		}
		size_t start = kPrefixLength;
		while (start < game_title.size() && game_title[start] == ' ')
			++start;
		// Nothing after the prefix: keep the game's title rather than show nothing.
		return start == game_title.size() ? game_title : game_title.substr(start);
	}

	std::optional<std::string> save_title(const std::string &bytes)
	{
		// u32 big-endian 4, then UTF-16LE text ending in a zero code unit.
		if (bytes.size() < 8 || bytes[0] != 0 || bytes[1] != 0 || bytes[2] != 0 || bytes[3] != 4)
			return std::nullopt;
		std::string title;
		for (size_t i = 4, chars = 0; i + 1 < bytes.size() && chars < kMaxTitleChars; i += 2, ++chars)
		{
			uint32_t unit = static_cast<uint8_t>(bytes[i]) | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i + 1])) << 8);
			if (unit == 0)
				return title.empty() ? std::nullopt : std::optional<std::string>(title);
			if (unit >= 0xD800 && unit <= 0xDBFF && i + 3 < bytes.size())
			{
				const uint32_t low = static_cast<uint8_t>(bytes[i + 2]) | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i + 3])) << 8);
				if (low < 0xDC00 || low > 0xDFFF)
					return std::nullopt;
				unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
				i += 2;
			}
			else if (unit < 0x20 || (unit >= 0xDC00 && unit <= 0xDFFF))
				return std::nullopt; // control characters or a lone surrogate: not a title
			title += to_utf8(unit);
		}
		return std::nullopt; // no terminator within the limit
	}

	AddResult add(const fs::path &root, Kind kind, const std::string &save_bytes, const Thumbnail *thumbnail, int64_t created_unix)
	{
		AddResult result;
		const auto title = save_title(save_bytes);
		if (!title || save_bytes.size() > kMaxSaveBytes)
		{
			result.error = "the game's save file does not look like an RDR2 save";
			return result;
		}
		const fs::path list_folder = root / kind_folder(kind);
		std::error_code ec;
		fs::create_directories(list_folder, ec);
		if (ec)
		{
			result.error = "could not create " + list_folder.u8string() + ": " + ec.message();
			return result;
		}

		uint64_t next_id = 1;
		for (const Entry &existing : list(root, kind))
			next_id = std::max(next_id, existing.id + 1);

		const std::string id = id_text(next_id);
		const fs::path staging = list_folder / (".staging-" + id);
		const fs::path final_folder = list_folder / id;
		fs::remove_all(staging, ec);
		ec.clear();
		fs::create_directory(staging, ec);
		if (ec)
		{
			result.error = "could not create the staging folder: " + ec.message();
			return result;
		}

		bool ok = portable_file::write(staging / "save.dat", save_bytes);
		bool has_thumb = false;
		if (ok && thumbnail != nullptr && thumbnail->valid())
		{
			std::string raw(kThumbMagic, 4);
			put_u32(raw, thumbnail->width);
			put_u32(raw, thumbnail->height);
			raw.append(reinterpret_cast<const char *>(thumbnail->rgba.data()), thumbnail->rgba.size());
			has_thumb = portable_file::write(staging / "thumb.raw", raw);
			ok = has_thumb;
		}
		const uint64_t sum = checksum(save_bytes);
		if (ok)
		{
			char hex[20];
			std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(sum));
			std::ostringstream ini;
			ini << "format=1\n"
				<< "kind=" << kind_folder(kind) << "\n"
				<< "created=" << created_unix << "\n"
				<< "size=" << save_bytes.size() << "\n"
				<< "checksum=" << hex << "\n"
				<< "title=" << one_line(*title) << "\n";
			ok = portable_file::write(staging / "entry.ini", ini.str());
		}
		if (ok)
		{
			fs::rename(staging, final_folder, ec);
			ok = !ec;
		}
		if (!ok)
		{
			std::error_code ignored;
			fs::remove_all(staging, ignored);
			result.error = "could not write the save into the library (disk full or no write access?)" + (ec ? ": " + ec.message() : std::string());
			return result;
		}

		Entry entry;
		entry.kind = kind;
		entry.id = next_id;
		entry.created_unix = created_unix;
		entry.title = library_title(*title);
		entry.save_size = save_bytes.size();
		entry.save_checksum = sum;
		entry.folder = final_folder;
		entry.has_thumbnail = has_thumb;
		result.entry = entry;
		return result;
	}

	std::vector<Entry> list(const fs::path &root, Kind kind)
	{
		std::vector<Entry> entries;
		const fs::path list_folder = root / kind_folder(kind);
		std::error_code ec;
		fs::directory_iterator it(list_folder, ec);
		if (ec)
			return entries;
		for (const fs::directory_entry &child : it)
		{
			std::error_code child_ec;
			if (!child.is_directory(child_ec))
				continue;
			const auto id = parse_id(child.path().filename().u8string());
			if (!id)
				continue; // ".staging-*" and anything foreign
			if (auto entry = load_entry(child.path(), kind, *id))
				entries.push_back(std::move(*entry));
		}
		std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.id > b.id; });
		return entries;
	}

	std::optional<std::string> read_verified(const Entry &entry, std::string &error)
	{
		if (!entry.readable)
		{
			error = "this entry is damaged (its description or save file is missing)";
			return std::nullopt;
		}
		auto bytes = portable_file::read(entry.save_path(), kMaxSaveBytes);
		if (!bytes)
		{
			error = "could not read the stored save";
			return std::nullopt;
		}
		if (bytes->size() != entry.save_size || checksum(*bytes) != entry.save_checksum)
		{
			error = "the stored save failed its integrity check (it changed since it was saved)";
			return std::nullopt;
		}
		if (!save_title(*bytes))
		{
			error = "the stored file is not an RDR2 save";
			return std::nullopt;
		}
		return bytes;
	}

	std::optional<Thumbnail> read_thumbnail(const Entry &entry)
	{
		const auto raw = portable_file::read(entry.thumbnail_path(), 12 + size_t(kMaxThumbSide) * kMaxThumbSide * 4);
		if (!raw || raw->size() < 12 || std::memcmp(raw->data(), kThumbMagic, 4) != 0)
			return std::nullopt;
		Thumbnail thumb;
		thumb.width = get_u32(*raw, 4);
		thumb.height = get_u32(*raw, 8);
		if (thumb.width == 0 || thumb.height == 0 || thumb.width > kMaxThumbSide || thumb.height > kMaxThumbSide ||
			raw->size() != 12 + size_t(thumb.width) * thumb.height * 4)
			return std::nullopt;
		thumb.rgba.assign(raw->begin() + 12, raw->end());
		return thumb;
	}

	bool remove(const Entry &entry, std::string &error)
	{
		// Only ever delete a folder that is one of our numbered entries.
		if (!parse_id(entry.folder.filename().u8string()))
		{
			error = "refusing to delete a folder that is not a library entry";
			return false;
		}
		std::error_code ec;
		fs::remove_all(entry.folder, ec);
		if (ec)
		{
			error = "could not remove " + entry.folder.u8string() + ": " + ec.message() + " (is it open somewhere?)";
			return false;
		}
		return true;
	}

	size_t excess(const fs::path &root, Kind kind, unsigned keep)
	{
		const size_t count = list(root, kind).size();
		return count > keep ? count - keep : 0;
	}

	size_t enforce_keep(const fs::path &root, Kind kind, unsigned keep, std::vector<std::string> &errors)
	{
		keep = std::clamp(keep, kMinKeep, kMaxKeep);
		const std::vector<Entry> entries = list(root, kind); // newest first
		size_t removed = 0;
		for (size_t i = keep; i < entries.size(); ++i)
		{
			std::string error;
			if (remove(entries[i], error))
				++removed;
			else
				errors.push_back(error);
		}
		return removed;
	}

	void clean_staging(const fs::path &root)
	{
		for (const Kind kind : { Kind::Quick, Kind::Auto })
		{
			std::error_code ec;
			fs::directory_iterator it(root / kind_folder(kind), ec);
			if (ec)
				continue;
			std::vector<fs::path> stale;
			for (const fs::directory_entry &child : it)
				if (child.path().filename().u8string().rfind(".staging-", 0) == 0)
					stale.push_back(child.path());
			for (const fs::path &path : stale)
			{
				std::error_code ignored;
				fs::remove_all(path, ignored);
			}
		}
	}
}
