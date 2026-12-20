#pragma once

#include <EngineCore/Version.h>

#include <string>

namespace Threading
{
	class CancellationToken;
}

namespace Editor
{
	// What VersionSource::Query found
	struct VersionReport
	{
		// This build has no source to check against (e.g. an archived build: its folder has no Version.cpp). Nothing
		// failed, so FailureReason stays empty and nothing else is set.
		bool bUnavailable = false;

		// Why the upstream's version couldn't be found, for a person to read (e.g. "No upstream for branch RZE-366");
		// empty when it was found
		std::string FailureReason;
		// The upstream's version, and where it was found (e.g. "origin/look-what-claude-can-do"), when it was
		Version::Number Upstream;
		std::string UpstreamName;

		// The version of the source this editor was built from, as it is on disk now (its Version.cpp), when there's
		// one: newer than the running build once it's pulled but not rebuilt
		bool bHasLocal = false;
		Version::Number Local;
	};

	// Where VersionCheck learns the newest version. This is its one seam: what's behind it (git, for now) can change
	// without the check or the title bar knowing.
	namespace VersionSource
	{
		// Finds the upstream's version and the local one. Blocks, on the network too, for up to a few timeouts: call it
		// off the main thread. Gives up early once cancellation is requested.
		VersionReport Query(const Threading::CancellationToken& cancellationToken);
	}
}
