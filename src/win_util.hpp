// Small Win32 helpers shared by the Windows-only parts of the addon.
#pragma once

#include <windows.h>
#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace rdr2max::win
{
	std::string to_utf8(const std::wstring &text);
	std::wstring from_utf8(const std::string &text);

	// "C:\\a\\b\\file.dll" -> "C:\\a\\b"
	std::wstring parent_directory(const std::wstring &path);
	std::wstring module_path(HMODULE module); // nullptr = host executable
	std::wstring file_name(const std::wstring &path);

	std::optional<std::wstring> known_folder_documents();
	std::optional<std::wstring> local_app_data();
	std::optional<std::wstring> saved_games(); // %USERPROFILE%\Saved Games (may be redirected)

	bool file_exists(const std::wstring &path);
	bool directory_exists(const std::wstring &path);

	std::optional<std::string> read_file(const std::wstring &path, size_t max_bytes);

	// Writes to "<path>.rdr2max-tmp" and moves it over `path`, so a crash or a
	// full disk can never leave a half-written file behind. Clears and then
	// restores the read-only attribute as asked.
	bool write_file_atomic(const std::wstring &path, const std::string &contents, bool read_only_after, std::wstring &error);

	// The fixed file version from the version resource, e.g. {1, 0, 1491, 50}.
	std::optional<std::array<uint32_t, 4>> file_version(const std::wstring &path);

	std::string format_version(const std::array<uint32_t, 4> &version);

	bool set_read_only(const std::wstring &path, bool read_only);
	bool is_read_only(const std::wstring &path);

	struct FileStamp
	{
		FILETIME last_write {};
		uint64_t size = 0;
		bool exists = false;
		bool operator==(const FileStamp &other) const;
		bool operator!=(const FileStamp &other) const { return !(*this == other); }
	};
	FileStamp stamp(const std::wstring &path);

	std::wstring last_error_message(DWORD code);

	// GetProcAddress typed as the real function (the double cast avoids
	// MinGW's -Wcast-function-type noise without hiding real mismatches elsewhere).
	template <typename Fn>
	Fn get_proc(HMODULE module, const char *name)
	{
		return module ? reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(module, name))) : nullptr;
	}
}
