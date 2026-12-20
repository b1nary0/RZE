#include <Utils/Platform/Linux/SpawnProcessLinux.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <thread>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace
{
	// Ours, less the variables extraEnvironment names, then extraEnvironment: "NAME=value" entries
	std::vector<std::string> MergeEnvironment(const std::vector<std::pair<std::string, std::string>>& extraEnvironment)
	{
		std::vector<std::string> merged;
		for (char** variable = environ; *variable != nullptr; ++variable)
		{
			const std::string entry(*variable);
			const std::string name = entry.substr(0, entry.find('='));
			const bool bReplaced = std::any_of(extraEnvironment.begin(), extraEnvironment.end(), [&name](const std::pair<std::string, std::string>& extra)
				{
					return extra.first == name;
				});
			if (!bReplaced)
			{
				merged.push_back(entry);
			}
		}

		for (const std::pair<std::string, std::string>& variable : extraEnvironment)
		{
			merged.push_back(variable.first + "=" + variable.second);
		}
		return merged;
	}

	// A waitpid status as Spawn::Wait reports it
	int ToExitCode(int status)
	{
		if (WIFEXITED(status))
		{
			return WEXITSTATUS(status);
		}

		if (WIFSIGNALED(status))
		{
			return 128 + WTERMSIG(status);
		}
		return -1;
	}
}

namespace Spawn
{
	pid_t Start(const std::string& program, const std::vector<std::string>& arguments, int outputFd, const Options& options)
	{
		// The program's own name is its first argument
		std::vector<char*> argv;
		argv.reserve(arguments.size() + 2);
		argv.push_back(const_cast<char*>(program.c_str()));
		for (const std::string& argument : arguments)
		{
			argv.push_back(const_cast<char*>(argument.c_str()));
		}
		argv.push_back(nullptr);

		posix_spawn_file_actions_t fileActions;
		posix_spawn_file_actions_init(&fileActions);
		posix_spawn_file_actions_addopen(&fileActions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
		if (outputFd == k_discardOutput)
		{
			posix_spawn_file_actions_addopen(&fileActions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
		}
		else if (outputFd != k_inheritOutput)
		{
			posix_spawn_file_actions_adddup2(&fileActions, outputFd, STDOUT_FILENO);
		}

		const int errorFd = options.ErrorFd == k_sameAsOutput ? outputFd : options.ErrorFd;
		if (errorFd == k_discardOutput)
		{
			posix_spawn_file_actions_addopen(&fileActions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
		}
		else if (errorFd != k_inheritOutput)
		{
			posix_spawn_file_actions_adddup2(&fileActions, errorFd, STDERR_FILENO);
		}

		// The child starts with no signals blocked or ignored, whatever the calling thread has. An ignored SIGPIPE, for
		// one, would keep a child writing to a closed pipe running.
		posix_spawnattr_t attributes;
		posix_spawnattr_init(&attributes);
		sigset_t signals;
		sigemptyset(&signals);
		posix_spawnattr_setsigmask(&attributes, &signals);
		sigfillset(&signals);
		posix_spawnattr_setsigdefault(&attributes, &signals);
		short flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
		if (options.bNewSession)
		{
			flags |= POSIX_SPAWN_SETSID;
		}

		posix_spawnattr_setflags(&attributes, flags);

		// Ours, unless there's something to add to it
		std::vector<std::string> environment;
		std::vector<char*> environmentPointers;
		char** childEnvironment = environ;
		if (!options.Environment.empty())
		{
			environment = MergeEnvironment(options.Environment);
			environmentPointers.reserve(environment.size() + 1);
			for (std::string& entry : environment)
			{
				environmentPointers.push_back(entry.data());
			}

			environmentPointers.push_back(nullptr);
			childEnvironment = environmentPointers.data();
		}

		pid_t pid = -1;
		const int error = posix_spawnp(&pid, program.c_str(), &fileActions, &attributes, argv.data(), childEnvironment);

		posix_spawnattr_destroy(&attributes);
		posix_spawn_file_actions_destroy(&fileActions);
		return error == 0 ? pid : -1;
	}

	int Wait(pid_t pid)
	{
		int status = 0;
		while (waitpid(pid, &status, 0) == -1)
		{
			if (errno != EINTR)
			{
				return -1;
			}
		}

		return ToExitCode(status);
	}

	bool WaitUntil(pid_t pid, std::chrono::steady_clock::time_point deadline, int& outExitCode)
	{
		// Asked again every few milliseconds: waitpid has no timeout
		constexpr std::chrono::milliseconds k_pollInterval(5);
		while (true)
		{
			int status = 0;
			const pid_t result = waitpid(pid, &status, WNOHANG);
			if (result == pid)
			{
				outExitCode = ToExitCode(status);
				return true;
			}

			if (result == -1 && errno != EINTR)
			{
				outExitCode = -1;
				return true;
			}

			if (std::chrono::steady_clock::now() >= deadline)
			{
				return false;
			}

			std::this_thread::sleep_for(k_pollInterval);
		}
	}

	void WaitInBackground(pid_t pid)
	{
		std::thread([pid]() { Wait(pid); }).detach();
	}
}
