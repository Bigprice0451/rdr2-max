#include "win_util.hpp"
#include <shlobj.h>
#include <vector>

namespace rdr2max::win
{
	std::string to_utf8(const std::wstring &text)
	{
		if (text.empty())
			return {};
		const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
		std::string result(size > 0 ? size : 0, '\0');
		if (size > 0)
			WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
		return result;
	}

	std::wstring from_utf8(const std::string &text)
	{
		if (text.empty())
			return {};
		const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
		std::wstring result(size > 0 ? size : 0, L'\0');
		if (size > 0)
			MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
		return result;
	}

	std::wstring parent_directory(const std::wstring &path)
	{
		const size_t slash = path.find_last_of(L"\\/");
		return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
	}

	std::wstring file_name(const std::wstring &path)
	{
		const size_t slash = path.find_last_of(L"\\/");
		return slash == std::wstring::npos ? path : path.substr(slash + 1);
	}

	std::wstring module_path(HMODULE module)
	{
		std::wstring buffer(MAX_PATH, L'\0');
		for (;;)
		{
			const DWORD length = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
			if (length == 0)
				return {};
			if (length < buffer.size())
			{
				buffer.resize(length);
				return buffer;
			}
			buffer.resize(buffer.size() * 2); // long path, try again
		}
	}

	static std::optional<std::wstring> known_folder(REFKNOWNFOLDERID id)
	{
		PWSTR raw = nullptr;
		if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) || raw == nullptr)
		{
			CoTaskMemFree(raw);
			return std::nullopt;
		}
		std::wstring path(raw);
		CoTaskMemFree(raw);
		return path;
	}

	// Uses the real Documents location, which may be redirected (e.g. OneDrive).
	std::optional<std::wstring> known_folder_documents() { return known_folder(FOLDERID_Documents); }
	std::optional<std::wstring> local_app_data() { return known_folder(FOLDERID_LocalAppData); }
	std::optional<std::wstring> saved_games() { return known_folder(FOLDERID_SavedGames); }

	bool file_exists(const std::wstring &path)
	{
		const DWORD attributes = GetFileAttributesW(path.c_str());
		return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
	}

	bool directory_exists(const std::wstring &path)
	{
		const DWORD attributes = GetFileAttributesW(path.c_str());
		return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
	}

	std::optional<std::string> read_file(const std::wstring &path, size_t max_bytes)
	{
		// Share everything: the game may have the file open at the same time.
		const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
			return std::nullopt;

		std::optional<std::string> result;
		LARGE_INTEGER size {};
		if (GetFileSizeEx(file, &size) && size.QuadPart >= 0 && static_cast<uint64_t>(size.QuadPart) <= max_bytes)
		{
			std::string data(static_cast<size_t>(size.QuadPart), '\0');
			DWORD read = 0;
			if (data.empty() || (ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) && read == data.size()))
				result = std::move(data);
		}
		CloseHandle(file);
		return result;
	}

	bool set_read_only(const std::wstring &path, bool read_only)
	{
		const DWORD attributes = GetFileAttributesW(path.c_str());
		if (attributes == INVALID_FILE_ATTRIBUTES)
			return false;
		const DWORD wanted = read_only ? (attributes | FILE_ATTRIBUTE_READONLY) : (attributes & ~FILE_ATTRIBUTE_READONLY);
		return wanted == attributes || SetFileAttributesW(path.c_str(), wanted);
	}

	bool is_read_only(const std::wstring &path)
	{
		const DWORD attributes = GetFileAttributesW(path.c_str());
		return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY);
	}

	std::string format_version(const std::array<uint32_t, 4> &v)
	{
		return std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]) + "." + std::to_string(v[3]);
	}

	std::optional<std::array<uint32_t, 4>> file_version(const std::wstring &path)
	{
		DWORD handle = 0;
		const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
		if (size == 0)
			return std::nullopt;
		std::vector<uint8_t> data(size);
		if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
			return std::nullopt;
		VS_FIXEDFILEINFO *fixed = nullptr;
		UINT fixed_size = 0;
		if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void **>(&fixed), &fixed_size) || fixed == nullptr || fixed_size < sizeof(VS_FIXEDFILEINFO))
			return std::nullopt;
		return std::array<uint32_t, 4> { HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS), HIWORD(fixed->dwFileVersionLS), LOWORD(fixed->dwFileVersionLS) };
	}

	bool write_file_atomic(const std::wstring &path, const std::string &contents, bool read_only_after, std::wstring &error)
	{
		const std::wstring temp = path + L".rdr2max-tmp";
		const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			error = L"cannot create temporary file: " + last_error_message(GetLastError());
			return false;
		}

		DWORD written = 0;
		const bool ok = WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr) && written == contents.size() && FlushFileBuffers(file);
		const DWORD write_error = GetLastError();
		CloseHandle(file);
		if (!ok)
		{
			DeleteFileW(temp.c_str());
			error = L"writing failed: " + last_error_message(write_error);
			return false;
		}

		// MoveFileEx refuses to replace a read-only file.
		const bool was_read_only = is_read_only(path);
		if (was_read_only)
			set_read_only(path, false);

		if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			const DWORD move_error = GetLastError();
			DeleteFileW(temp.c_str());
			if (was_read_only)
				set_read_only(path, true); // leave the original exactly as it was
			error = L"replacing the file failed: " + last_error_message(move_error);
			return false;
		}

		if (read_only_after)
			set_read_only(path, true);
		return true;
	}

	bool FileStamp::operator==(const FileStamp &other) const
	{
		return exists == other.exists && size == other.size &&
			last_write.dwLowDateTime == other.last_write.dwLowDateTime &&
			last_write.dwHighDateTime == other.last_write.dwHighDateTime;
	}

	FileStamp stamp(const std::wstring &path)
	{
		FileStamp result;
		WIN32_FILE_ATTRIBUTE_DATA data {};
		if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
		{
			result.exists = true;
			result.last_write = data.ftLastWriteTime;
			result.size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
		}
		return result;
	}

	std::wstring last_error_message(DWORD code)
	{
		wchar_t *buffer = nullptr;
		const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
		std::wstring message = length && buffer ? std::wstring(buffer, length) : L"error " + std::to_wstring(code);
		LocalFree(buffer);
		while (!message.empty() && (message.back() == L'\n' || message.back() == L'\r' || message.back() == L'.'))
			message.pop_back();
		return message;
	}
}
