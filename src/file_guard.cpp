#include "file_guard.hpp"
#include "win_util.hpp"
#include <windows.h>

namespace rdr2max::file_guard
{
	namespace
	{
		constexpr wchar_t kTempSuffix[] = L".rdr2max-tmp";
		constexpr int kMaxDepth = 16; // reshade-shaders is a few levels deep; guards against junction loops

		bool ensure_directory(const std::wstring &path)
		{
			if (path.empty() || win::directory_exists(path))
				return true;
			const std::wstring parent = win::parent_directory(path);
			if (!parent.empty() && parent != path && !ensure_directory(parent))
				return false;
			return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
		}

		bool same_file(const WIN32_FILE_ATTRIBUTE_DATA &a, const WIN32_FILE_ATTRIBUTE_DATA &b)
		{
			return a.nFileSizeHigh == b.nFileSizeHigh && a.nFileSizeLow == b.nFileSizeLow &&
				CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) == 0;
		}

		// Copies through a temporary file and a replace, so an interrupted
		// copy never leaves a truncated file under the real name. CopyFile
		// keeps the write time, which the backup comparison relies on.
		void copy_one(const std::wstring &from, const std::wstring &to, const std::string &name, bool only_missing, Result &result)
		{
			WIN32_FILE_ATTRIBUTE_DATA source {};
			if (!GetFileAttributesExW(from.c_str(), GetFileExInfoStandard, &source))
				return; // not present at the source: nothing to protect
			WIN32_FILE_ATTRIBUTE_DATA target {};
			const bool exists = GetFileAttributesExW(to.c_str(), GetFileExInfoStandard, &target) != 0;
			if (exists && (only_missing || same_file(source, target)))
			{
				++result.unchanged;
				return;
			}
			if (!ensure_directory(win::parent_directory(to)))
			{
				result.errors.push_back(name + ": could not create its folder");
				return;
			}
			// Simultaneous guard launches stage independent copies.
			const std::wstring temp = to + L"." + std::to_wstring(GetCurrentProcessId()) + kTempSuffix;
			if (!CopyFileW(from.c_str(), temp.c_str(), FALSE))
			{
				result.errors.push_back(name + ": " + win::to_utf8(win::last_error_message(GetLastError())));
				return;
			}
			// A launcher or player can install an updated file during the copy.
			// In restore mode let the first completed install win atomically.
			const DWORD flags = MOVEFILE_WRITE_THROUGH | (only_missing ? 0 : MOVEFILE_REPLACE_EXISTING);
			if (!MoveFileExW(temp.c_str(), to.c_str(), flags))
			{
				const DWORD error = GetLastError();
				SetFileAttributesW(temp.c_str(), FILE_ATTRIBUTE_NORMAL);
				DeleteFileW(temp.c_str());
				if (only_missing && (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS))
				{
					++result.unchanged;
					return;
				}
				result.errors.push_back(name + ": " + win::to_utf8(win::last_error_message(error)));
				return;
			}
			++result.copied;
			result.copied_names.push_back(name);
		}

		void copy_folder(const std::wstring &from, const std::wstring &to, const std::string &name, bool only_missing, Result &result, int depth)
		{
			if (depth > kMaxDepth)
				return;
			WIN32_FIND_DATAW entry {};
			const HANDLE find = FindFirstFileW((from + L"\\*").c_str(), &entry);
			if (find == INVALID_HANDLE_VALUE)
				return;
			do
			{
				const std::wstring child = entry.cFileName;
				if (child == L"." || child == L"..")
					continue;
				if (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
					continue; // never follow links out of the folder
				const std::string child_name = name + "\\" + win::to_utf8(child);
				if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
					copy_folder(from + L"\\" + child, to + L"\\" + child, child_name, only_missing, result, depth + 1);
				else if (child.size() < wcslen(kTempSuffix) || child.compare(child.size() - wcslen(kTempSuffix), std::wstring::npos, kTempSuffix) != 0)
					copy_one(from + L"\\" + child, to + L"\\" + child, child_name, only_missing, result);
			} while (FindNextFileW(find, &entry));
			FindClose(find);
		}
	}

	std::wstring guard_root()
	{
		const auto local = win::local_app_data();
		return local ? *local + L"\\RDR2Max" : std::wstring();
	}

	std::wstring backup_root()
	{
		const std::wstring root = guard_root();
		return root.empty() ? root : root + L"\\files";
	}

	Result mirror(const std::wstring &from, const std::wstring &to, bool only_missing)
	{
		Result result;
		if (from.empty() || to.empty() || !win::directory_exists(from))
		{
			result.errors.push_back("source folder not found: " + win::to_utf8(from));
			return result;
		}
		for (const wchar_t *file : kProtectedFiles)
			copy_one(from + L"\\" + file, to + L"\\" + file, win::to_utf8(file), only_missing, result);
		for (const wchar_t *folder : kProtectedFolders)
			copy_folder(from + L"\\" + folder, to + L"\\" + folder, win::to_utf8(folder), only_missing, result, 0);
		return result;
	}
}
