#include <Services/VersionSource.h>

#include <EngineCore/Threading/CancellationToken.h>

#include <Utils/Platform/File.h>
#include <Utils/Platform/Filepath.h>
#include <Utils/Platform/Process.h>

#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

// The source is git: the branch's upstream holds the newest Version.cpp. Nothing is written to the repository: no refs,
// no FETCH_HEAD, so what tools like RZGit show as ahead and behind doesn't change.
namespace
{
	// Version.cpp in the source folder (EDirectoryContext::Source), the one this editor was built from
	const char* const k_versionSourcePath = "Engine/Src/EngineCore/Version.cpp";

	// How long one git call may take. A fetch waits on the network.
	constexpr std::chrono::seconds k_gitTimeout(15);

	using Lines = std::vector<std::string>;

	// Set for every git call, so nothing can prompt (no terminal, no askpass, no credential manager window) and reads
	// take no index lock, so a git tool running at the same time isn't held up
	const std::vector<std::pair<std::string, std::string>> k_gitEnvironment = {
		{ "GIT_TERMINAL_PROMPT", "0" },
		// An empty GIT_ASKPASS alone falls through to core.askPass and SSH_ASKPASS: all three are emptied
		{ "GIT_ASKPASS", "" },
		{ "SSH_ASKPASS", "" },
		// Git Credential Manager (Windows) asks in a window otherwise
		{ "GCM_INTERACTIVE", "never" },
		{ "GIT_OPTIONAL_LOCKS", "0" }
	};

	class Git
	{
	public:
		Git(const std::string& folder, const Threading::CancellationToken& cancellationToken)
			: m_folder(folder)
			, m_cancellationToken(cancellationToken)
		{
		}

		// Runs git in the folder, with nothing that could prompt and no automatic maintenance, and keeps its stdout's
		// lines. True if it exited with 0. Otherwise false, and GetFailureReason says why: failureReason if it ran and
		// failed, else what kept it from running to the end (no git, the timeout, a stop). Only read after a false.
		bool Run(const Lines& arguments, const std::string& failureReason)
		{
			Lines allArguments = {
				"-C", m_folder,
				"-c", "core.askPass=",
				"-c", "credential.interactive=never",
				"-c", "maintenance.auto=false",
				"-c", "gc.auto=0"
			};
			allArguments.insert(allArguments.end(), arguments.begin(), arguments.end());

			Process::RunOptions options;
			options.Environment = k_gitEnvironment;
			options.Timeout = k_gitTimeout;

			m_lines.clear();
			int exitCode = 0;
			const Process::ERunResult result = Process::Run("git", allArguments, options,
				Process::OutputLineSink([this](const std::string& line) { m_lines.push_back(line); }),
				Process::StopQuery([this]() { return m_cancellationToken.IsCancellationRequested(); }),
				exitCode);

			switch (result)
			{
			case Process::ERunResult::Exited:
				m_failureReason = failureReason;
				break;
			case Process::ERunResult::NotStarted:
				m_failureReason = "Git isn't installed, or isn't on PATH";
				break;
			case Process::ERunResult::TimedOut:
				m_failureReason = "Git took longer than " + std::to_string(k_gitTimeout.count()) + " s (offline?)";
				break;
			case Process::ERunResult::Stopped:
				m_failureReason = "The check was stopped";
				break;
			}
			return result == Process::ERunResult::Exited && exitCode == 0;
		}

		const Lines& GetLines() const { return m_lines; }
		const std::string& GetFailureReason() const { return m_failureReason; }

	private:
		std::string m_folder;
		const Threading::CancellationToken& m_cancellationToken;
		Lines m_lines;
		std::string m_failureReason;
	};

	// The field of a tab-separated line, empty if it has fewer
	std::string GetField(const std::string& line, size_t index)
	{
		size_t start = 0;
		for (size_t field = 0; field < index; ++field)
		{
			start = line.find('\t', start);
			if (start == std::string::npos)
			{
				return std::string();
			}

			++start;
		}
		return line.substr(start, line.find('\t', start) - start);
	}

	std::string JoinLines(const Lines& lines)
	{
		std::string text;
		for (const std::string& line : lines)
		{
			text += line;
			text += '\n';
		}
		return text;
	}

	// Sets the report's Upstream and UpstreamName. Returns why it couldn't, or nothing when it could.
	std::string FindUpstreamVersion(Git& git, Editor::VersionReport& report)
	{
		// Every branch, the one checked out marked "*", with its upstream: the remote, the branch's name there, and the
		// short name ("origin/<branch>")
		if (!git.Run({ "for-each-ref", "--format=%(HEAD)\t%(refname:short)\t%(upstream:remotename)\t%(upstream:remoteref)\t%(upstream:short)", "refs/heads/" },
			"The editor wasn't built from a git checkout"))
		{
			return git.GetFailureReason();
		}

		const Lines::const_iterator current = std::find_if(git.GetLines().begin(), git.GetLines().end(), [](const std::string& line)
			{
				return GetField(line, 0) == "*";
			});
		if (current == git.GetLines().end())
		{
			return "No branch is checked out (a detached HEAD)";
		}

		const std::string branch = GetField(*current, 1);
		const std::string remote = GetField(*current, 2);
		const std::string remoteRef = GetField(*current, 3);
		const std::string upstreamName = GetField(*current, 4);
		if (remote.empty() || remoteRef.empty())
		{
			return "No upstream for branch " + branch;
		}

		// The upstream's commit on the remote now
		if (!git.Run({ "ls-remote", remote, remoteRef }, "Couldn't reach " + remote + " (offline?)"))
		{
			return git.GetFailureReason();
		}

		const Lines::const_iterator remoteLine = std::find_if(git.GetLines().begin(), git.GetLines().end(), [&remoteRef](const std::string& line)
			{
				return GetField(line, 1) == remoteRef;
			});
		if (remoteLine == git.GetLines().end())
		{
			return upstreamName + " isn't on " + remote;
		}

		const std::string hash = GetField(*remoteLine, 0);

		// Fetched only if it isn't here already, and by its hash, so no ref is written
		if (!git.Run({ "cat-file", "-e", hash + "^{commit}" }, "")
			&& !git.Run({ "fetch", "--quiet", "--no-tags", "--no-recurse-submodules", "--no-write-fetch-head", "--refmap=", remote, hash }, "Couldn't fetch " + upstreamName))
		{
			return git.GetFailureReason();
		}

		// Run in Version.cpp's folder, so "./" is beside it
		if (!git.Run({ "show", hash + ":./Version.cpp" }, upstreamName + " has no " + k_versionSourcePath))
		{
			return git.GetFailureReason();
		}

		if (!Version::ParseSource(JoinLines(git.GetLines()), report.Upstream))
		{
			return "Couldn't read the version in " + upstreamName + "'s Version.cpp";
		}

		report.UpstreamName = upstreamName;
		return std::string();
	}
}

namespace Editor
{
	namespace VersionSource
	{
		VersionReport Query(const Threading::CancellationToken& cancellationToken)
		{
			VersionReport report;

			const Filepath versionSource(k_versionSourcePath);
			if (!versionSource.Exists())
			{
				report.FailureReason = "The editor's source isn't here (" + versionSource.GetRelativePath() + ")";
				return report;
			}

			// Read's result isn't used: it says false once the file is closed again. An unread file's empty content fails
			// to parse.
			File localFile(versionSource);
			localFile.Read();
			report.bHasLocal = Version::ParseSource(localFile.Content(), report.Local);

			Git git(versionSource.GetAbsoluteDirectoryPath(), cancellationToken);
			report.FailureReason = FindUpstreamVersion(git, report);
			return report;
		}
	}
}
