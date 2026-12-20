#pragma once

#include <Services/VersionSource.h>

#include <Utils/PrimitiveDefs.h>

#include <memory>

class AsyncOperation;

namespace Editor
{
	enum class EVersionStatus : U8
	{
		// No check has been started
		NotChecked,
		// One is running
		Checking,
		// The running build is the newest there is
		UpToDate,
		// The upstream or this checkout has a newer version (VersionCheck::IsUpstreamNewer, IsLocalNewer)
		UpdateAvailable,
		// The upstream couldn't be checked (VersionReport::FailureReason), whatever this checkout has
		CheckFailed,
		// This build has nothing to check against (VersionReport::bUnavailable): shown as nothing, like NotChecked
		Unavailable
	};

	// The status a finished check's report gives: Unavailable before CheckFailed, then UpdateAvailable or UpToDate
	EVersionStatus GetVersionStatus(const VersionReport& report);

	// Whether a newer version than the running build is out: on the branch's upstream, or in this checkout, pulled but
	// not rebuilt. Asks VersionSource on a background worker. Draws nothing: the title bar shows its status.
	// Owned by EditorContext.
	class VersionCheck
	{
	public:
		VersionCheck() = default;
		~VersionCheck() = default;

		VersionCheck(const VersionCheck&) = delete;
		VersionCheck& operator=(const VersionCheck&) = delete;

	public:
		// Starts a check, shown as a background task. Ignored while one is running. Not from the constructor, so tests
		// that make an EditorContext don't run git.
		void Start();

		EVersionStatus GetStatus() const { return m_status; }
		// What the last finished check found
		const VersionReport& GetReport() const { return m_report; }

		bool IsUpstreamNewer() const;
		bool IsLocalNewer() const;

	private:
		void Finish(const VersionReport& report);

	private:
		std::shared_ptr<AsyncOperation> m_operation;
		VersionReport m_report;
		EVersionStatus m_status = EVersionStatus::NotChecked;
	};
}
