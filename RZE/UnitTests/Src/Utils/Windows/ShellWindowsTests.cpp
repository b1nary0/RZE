#include <doctest/doctest.h>

#include <Utils/Platform/Filepath.h>
#include <Utils/Platform/Shell.h>

#include <TestFolder.h>

#include <filesystem>
#include <string>

#include <Windows.h>

namespace
{
	// Gives this process its own Recycle Bin settings for the drive the tests are on, while it's in scope. The user's
	// aren't touched: HKEY_CURRENT_USER is an empty key of the test's own meanwhile.
	class ScopedRecycleBinSettings
	{
	public:
		ScopedRecycleBinSettings()
		{
			REQUIRE(RegCreateKeyExW(HKEY_CURRENT_USER, k_testKey, 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &m_user, nullptr) == ERROR_SUCCESS);
			REQUIRE(RegOverridePredefKey(HKEY_CURRENT_USER, m_user) == ERROR_SUCCESS);
		}

		~ScopedRecycleBinSettings()
		{
			RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
			RegCloseKey(m_user);
			RegDeleteTreeW(HKEY_CURRENT_USER, k_testKey);
		}

		ScopedRecycleBinSettings(const ScopedRecycleBinSettings&) = delete;
		ScopedRecycleBinSettings& operator=(const ScopedRecycleBinSettings&) = delete;

		void SetForDriveOf(const Filepath& path, const wchar_t* name, DWORD value) const
		{
			wchar_t root[MAX_PATH + 1] = {};
			wchar_t volume[64] = {};
			REQUIRE(GetVolumePathNameW(std::filesystem::path(path.GetAbsolutePath()).c_str(), root, MAX_PATH));
			REQUIRE(GetVolumeNameForVolumeMountPointW(root, volume, 64));
			// "\\?\Volume{<guid>}\" without what's around the braces
			std::wstring guid = volume;
			guid = guid.substr(guid.find(L'{'));
			guid.pop_back();
			Set(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\" + guid, name, value);
		}

		void Set(const std::wstring& key, const wchar_t* name, DWORD value) const
		{
			// Volatile like the key it's in, which can't hold any other kind
			HKEY created = nullptr;
			REQUIRE(RegCreateKeyExW(m_user, key.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &created, nullptr) == ERROR_SUCCESS);
			CHECK(RegSetValueExW(created, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS);
			RegCloseKey(created);
		}

	private:
		static constexpr wchar_t k_testKey[] = L"Software\\RZEUnitTests_RecycleBin";
		HKEY m_user = nullptr;
	};

	constexpr uintmax_t k_MB = 1024 * 1024;

	Filepath AddFileOfSize(const ScopedTestFolder& folder, const std::string& relativePath, uintmax_t size)
	{
		const Filepath file = folder.AddFile(relativePath);
		std::filesystem::resize_file(file.GetAbsolutePath(), size);
		return file;
	}
}

TEST_CASE("Shell::CheckRecycleBin finds a file too big from one byte over the drive's limit")
{
	const ScopedTestFolder folder("UnitTestsTemp_Shell");
	const ScopedRecycleBinSettings settings;
	settings.SetForDriveOf(folder.Get(), L"MaxCapacity", 2);

	CHECK(Shell::CheckRecycleBin(AddFileOfSize(folder, "Fits.bin", 2 * k_MB)) == Shell::ERecycleCheck::Fits);
	const Filepath tooBig = AddFileOfSize(folder, "TooBig.bin", 2 * k_MB + 1);
	CHECK(Shell::CheckRecycleBin(tooBig) == Shell::ERecycleCheck::TooBig);
	// Without asking
	CHECK_FALSE(Shell::MoveToRecycleBin(tooBig, Shell::EUnrecyclable::Keep));
	CHECK(tooBig.Exists());
}

TEST_CASE("Shell::CheckRecycleBin adds up everything in a folder")
{
	const ScopedTestFolder folder("UnitTestsTemp_Shell");
	const ScopedRecycleBinSettings settings;
	settings.SetForDriveOf(folder.Get(), L"MaxCapacity", 2);
	const Filepath vehicles = AddFileOfSize(folder, "Vehicles/Tank.bin", k_MB).GetParentFolder();
	AddFileOfSize(folder, "Vehicles/Planes/Jet.bin", k_MB);
	CHECK(Shell::CheckRecycleBin(vehicles) == Shell::ERecycleCheck::Fits);

	AddFileOfSize(folder, "Vehicles/Planes/Old/Biplane.bin", 1);
	CHECK(Shell::CheckRecycleBin(vehicles) == Shell::ERecycleCheck::TooBig);
}

TEST_CASE("Shell::CheckRecycleBin finds a Recycle Bin that's turned off")
{
	const ScopedTestFolder folder("UnitTestsTemp_Shell");
	const Filepath tank = folder.AddFile("Tank.meshasset");
	const ScopedRecycleBinSettings settings;
	// The drive's settings aren't there until its Recycle Bin is first used
	REQUIRE(Shell::CheckRecycleBin(tank) == Shell::ERecycleCheck::Fits);

	SUBCASE("in its settings")
	{
		settings.SetForDriveOf(tank, L"NukeOnDelete", 1);
	}
	SUBCASE("by policy")
	{
		settings.Set(L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoRecycleFiles", 1);
	}

	CHECK(Shell::CheckRecycleBin(tank) == Shell::ERecycleCheck::NoRecycleBin);
	// Windows would delete it permanently without asking
	CHECK_FALSE(Shell::MoveToRecycleBin(tank, Shell::EUnrecyclable::Ask));
	CHECK(tank.Exists());
}
