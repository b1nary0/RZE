#include <Utils/Platform/Shell.h>

#include <Utils/Platform/Filepath.h>
#include <Utils/Platform/Folders.h>

#include <filesystem>
#include <string>

#include <Windows.h>
#include <dwmapi.h>
#include <shellapi.h>

namespace
{
	// A DWORD in the registry, or missing if it isn't there
	DWORD ReadRegistryNumber(HKEY root, const std::wstring& key, const wchar_t* name, DWORD missing)
	{
		DWORD value = 0;
		DWORD size = sizeof(value);
		return RegGetValueW(root, key.c_str(), name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS ? value : missing;
	}

	// The "Do not move deleted files to the Recycle Bin" policy, for this user or for everyone
	bool IsRecycleBinOffByPolicy()
	{
		const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer";
		return ReadRegistryNumber(HKEY_CURRENT_USER, key, L"NoRecycleFiles", 0) != 0
			|| ReadRegistryNumber(HKEY_LOCAL_MACHINE, key, L"NoRecycleFiles", 0) != 0;
	}

	// The registry key with the Recycle Bin's settings for the drive path is on. Empty if that drive has none, or it's
	// turned off.
	std::wstring FindRecycleBinKey(const std::filesystem::path& path)
	{
		wchar_t root[MAX_PATH + 1] = {};
		if (!GetVolumePathNameW(path.c_str(), root, MAX_PATH) || GetDriveTypeW(root) != DRIVE_FIXED)
		{
			return std::wstring();
		}

		// "\\?\Volume{<guid>}\", which a drive letter made with subst doesn't have
		wchar_t volume[64] = {};
		if (!GetVolumeNameForVolumeMountPointW(root, volume, 64))
		{
			return std::wstring();
		}
		const std::wstring name = volume;
		const size_t start = name.find(L'{');
		const size_t end = name.find(L'}');
		if (start == std::wstring::npos || end == std::wstring::npos)
		{
			return std::wstring();
		}
		const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\" + name.substr(start, end - start + 1);
		const bool isOff = IsRecycleBinOffByPolicy() || ReadRegistryNumber(HKEY_CURRENT_USER, key, L"NukeOnDelete", 0) != 0;
		return isOff ? std::wstring() : key;
	}

	// The window a question from the shell belongs to, so it can't open behind it. None while that's cloaked, as the main
	// window is until Window::Reveal: a cloaked window hides the ones it owns too, and nobody would see the question.
	HWND GetQuestionOwner()
	{
		const HWND window = GetActiveWindow();
		DWORD cloaked = 0;
		const bool isHidden = SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
		return isHidden ? nullptr : window;
	}
}

namespace Shell
{
	bool ShowInFileBrowser(const Filepath& path)
	{
		std::error_code error;
		const std::filesystem::path absolute(path.GetAbsolutePath());
		const bool isFolder = std::filesystem::is_directory(absolute, error);
		if (!isFolder && !std::filesystem::is_regular_file(absolute, error))
		{
			return false;
		}

		// Explorer selects a file given "/select,<path>", and opens a folder given just its path
		const std::wstring arguments = (isFolder ? L"\"" : L"/select,\"") + absolute.wstring() + L"\"";
		const HINSTANCE result = ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
		// Anything above 32 is success
		return reinterpret_cast<INT_PTR>(result) > 32;
	}

	const char* GetFileBrowserName()
	{
		return "Explorer";
	}

	const char* GetRecycleBinName()
	{
		return "Recycle Bin";
	}

	ERecycleCheck CheckRecycleBin(const Filepath& path)
	{
		const std::wstring key = FindRecycleBinKey(std::filesystem::path(path.GetAbsolutePath()).lexically_normal());
		if (key.empty())
		{
			return ERecycleCheck::NoRecycleBin;
		}

		// Not there until the drive's Recycle Bin is first used
		const DWORD noLimit = MAXDWORD;
		const DWORD limitInMB = ReadRegistryNumber(HKEY_CURRENT_USER, key, L"MaxCapacity", noLimit);
		if (limitInMB == noLimit)
		{
			return ERecycleCheck::Fits;
		}
		return Folders::IsBiggerThan(path, static_cast<U64>(limitInMB) * 1024 * 1024) ? ERecycleCheck::TooBig : ERecycleCheck::Fits;
	}

	bool MoveToRecycleBin(const Filepath& path, EUnrecyclable unrecyclable)
	{
		std::error_code error;
		const std::filesystem::path absolute(path.GetAbsolutePath());
		if (!std::filesystem::exists(absolute, error))
		{
			return false;
		}

		if (unrecyclable != EUnrecyclable::Delete)
		{
			// With these flags, Windows deletes it permanently without asking where there's no Recycle Bin. Where it's
			// turned off, no flag makes it ask.
			const ERecycleCheck check = CheckRecycleBin(path);
			if (check == ERecycleCheck::NoRecycleBin || (check == ERecycleCheck::TooBig && unrecyclable == EUnrecyclable::Keep))
			{
				return false;
			}
		}

		// The shell takes a list of paths, each ending in a null, with one more null after the last
		const std::wstring from = absolute.lexically_normal().wstring() + L'\0';

		SHFILEOPSTRUCTW operation = {};
		operation.hwnd = GetQuestionOwner();
		operation.wFunc = FO_DELETE;
		operation.pFrom = from.c_str();
		// Allowing undo is what sends it to the Recycle Bin rather than deleting it
		operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
		if (unrecyclable != EUnrecyclable::Delete)
		{
			// Without this, something too big is deleted permanently, and that's reported as success. For Keep too, in
			// case CheckRecycleBin was wrong.
			operation.fFlags |= FOF_WANTNUKEWARNING;
		}
		return SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
	}
}
