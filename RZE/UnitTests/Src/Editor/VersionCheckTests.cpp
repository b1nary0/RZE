#include <doctest/doctest.h>

#include <Services/VersionCheck.h>

#include <EngineCore/Version.h>

namespace
{
	Version::Number GetNewerThanRunning()
	{
		Version::Number newer = Version::GetNumber();
		++newer.Patch;
		return newer;
	}

	// What a check that found the upstream at the running build's version reports
	Editor::VersionReport GetUpToDateReport()
	{
		Editor::VersionReport report;
		report.Upstream = Version::GetNumber();
		report.UpstreamName = "origin/main";
		report.bHasLocal = true;
		report.Local = Version::GetNumber();
		return report;
	}
}

TEST_CASE("GetVersionStatus: a build with no source to check against is Unavailable, not CheckFailed")
{
	Editor::VersionReport report;
	report.bUnavailable = true;
	CHECK(Editor::GetVersionStatus(report) == Editor::EVersionStatus::Unavailable);

	// Checked before a failure
	report.FailureReason = "Git isn't installed, or isn't on PATH";
	CHECK(Editor::GetVersionStatus(report) == Editor::EVersionStatus::Unavailable);
}

TEST_CASE("GetVersionStatus: a failure is CheckFailed, even with a newer version in this checkout")
{
	Editor::VersionReport report;
	report.FailureReason = "Couldn't reach origin (offline?)";
	CHECK(Editor::GetVersionStatus(report) == Editor::EVersionStatus::CheckFailed);

	report.bHasLocal = true;
	report.Local = GetNewerThanRunning();
	CHECK(Editor::GetVersionStatus(report) == Editor::EVersionStatus::CheckFailed);
}

TEST_CASE("GetVersionStatus: a newer upstream or a newer local version is UpdateAvailable")
{
	Editor::VersionReport upstreamNewer = GetUpToDateReport();
	upstreamNewer.Upstream = GetNewerThanRunning();
	CHECK(Editor::GetVersionStatus(upstreamNewer) == Editor::EVersionStatus::UpdateAvailable);

	Editor::VersionReport localNewer = GetUpToDateReport();
	localNewer.Local = GetNewerThanRunning();
	CHECK(Editor::GetVersionStatus(localNewer) == Editor::EVersionStatus::UpdateAvailable);
}

TEST_CASE("GetVersionStatus: the running build's version upstream and here is UpToDate")
{
	CHECK(Editor::GetVersionStatus(GetUpToDateReport()) == Editor::EVersionStatus::UpToDate);

	// A local version that isn't read doesn't count
	Editor::VersionReport noLocal = GetUpToDateReport();
	noLocal.bHasLocal = false;
	noLocal.Local = GetNewerThanRunning();
	CHECK(Editor::GetVersionStatus(noLocal) == Editor::EVersionStatus::UpToDate);
}
