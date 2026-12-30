#include <doctest/doctest.h>

#include <TestPaths.h>

#include <Utils/Platform/Folders.h>

#include <TestFolder.h>

#include <filesystem>
#include <string>
#include <vector>

TEST_CASE("Folders::ListSubfolders lists only the folders directly inside, sorted by name ignoring case")
{
	const ScopedTestFolder folder("UnitTestsTemp_Folders");
	folder.AddFolder("Zeta");
	folder.AddFolder("alpha");
	folder.AddFolder("alpha/Nested");
	folder.AddFile("Beta.txt");

	std::vector<std::string> paths;
	for (const Filepath& subfolder : Folders::ListSubfolders(folder.Get()))
	{
		paths.push_back(subfolder.GetRelativePath());
	}

	const std::string root = folder.Get().GetRelativePath();
	CHECK(paths == std::vector<std::string>{ root + NativePath("/alpha"), root + NativePath("/Zeta") });
}

TEST_CASE("Folders::ListSubfolders of a folder that doesn't exist is empty")
{
	CHECK(Folders::ListSubfolders(Filepath("UnitTestsTemp_NoSuchFolder")).empty());
}

TEST_CASE("Folders::FindFiles finds files with the extension in subfolders too, sorted by path")
{
	const ScopedTestFolder folder("UnitTestsTemp_Folders");
	folder.AddFile("b.meshasset");
	folder.AddFile("Vehicles/Tank.MESHASSET");
	folder.AddFile("Vehicles/Air/Plane.meshasset");
	folder.AddFile("A.meshasset");
	folder.AddFile("notes.txt");
	folder.AddFolder("Empty");

	std::vector<std::string> paths;
	for (const Filepath& file : Folders::FindFiles(folder.Get(), ".meshasset"))
	{
		paths.push_back(file.GetRelativePath());
	}

	const std::string root = folder.Get().GetRelativePath();
	CHECK(paths == std::vector<std::string>{ root + NativePath("/A.meshasset"), root + NativePath("/b.meshasset"), root + NativePath("/Vehicles/Air/Plane.meshasset"), root + NativePath("/Vehicles/Tank.MESHASSET") });
}

TEST_CASE("Folders::FindFiles finds nothing in a folder that doesn't exist")
{
	CHECK(Folders::FindFiles(Filepath("UnitTestsTemp_NoSuchFolder"), ".scene").empty());
}

TEST_CASE("Folders::IsBiggerThan adds up every file under a folder, or takes a file's own size")
{
	const ScopedTestFolder folder("UnitTestsTemp_Folders");
	const Filepath tank = folder.AddFile("Vehicles/Tank.bin");
	const Filepath plane = folder.AddFile("Vehicles/Air/Plane.bin");
	folder.AddFolder("Vehicles/Empty");
	std::filesystem::resize_file(tank.GetAbsolutePath(), 60);
	std::filesystem::resize_file(plane.GetAbsolutePath(), 40);

	CHECK(Folders::IsBiggerThan(folder.Get(), 99));
	CHECK_FALSE(Folders::IsBiggerThan(folder.Get(), 100));
	CHECK(Folders::IsBiggerThan(tank, 59));
	CHECK_FALSE(Folders::IsBiggerThan(tank, 60));
}

TEST_CASE("Folders::IsBiggerThan is false for a path that isn't there")
{
	CHECK_FALSE(Folders::IsBiggerThan(Filepath("UnitTestsTemp_NoSuchFolder"), 0));
}
