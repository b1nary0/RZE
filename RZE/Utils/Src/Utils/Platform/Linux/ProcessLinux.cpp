#include <Utils/Platform/Process.h>

#include <Utils/Platform/Linux/SpawnProcessLinux.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace Process
{
	const std::string& GetExecutablePath()
	{
		static const std::string s_executablePath = []()
			{
				// The kernel keeps a link to the running executable
				std::error_code error;
				return std::filesystem::read_symlink("/proc/self/exe", error).string();
			}();
		return s_executablePath;
	}

	bool FindEnvironmentVariable(const std::string& name, std::string& outValue)
	{
		const char* const value = std::getenv(name.c_str());
		if (value == nullptr)
		{
			return false;
		}
		outValue = value;
		return true;
	}

	bool RunScript(const std::string& scriptAbsolutePath, const OutputLineSink& onOutputLine, const StopQuery& shouldStop, int& outExitCode)
	{
		// Neither end is passed on to children as is: the script gets the write end as its stdout and stderr
		int pipeEnds[2];
		if (pipe2(pipeEnds, O_CLOEXEC) != 0)
		{
			return false;
		}
		const int readPipe = pipeEnds[0];
		const int writePipe = pipeEnds[1];

		// Named, as cmd.exe is on Windows, so the script runs even without its execute bit
		const pid_t pid = Spawn::Start("/bin/sh", { scriptAbsolutePath }, writePipe);
		// Closed here so the read below ends once the child (and anything it started) exits
		close(writePipe);
		if (pid == -1)
		{
			close(readPipe);
			return false;
		}

		OutputLines lines(onOutputLine, shouldStop);
		char buffer[2048];
		while (true)
		{
			const ssize_t bytesRead = read(readPipe, buffer, sizeof(buffer));
			if (bytesRead < 0 && errno == EINTR)
			{
				continue;
			}

			if (bytesRead <= 0 || !lines.Append(buffer, static_cast<size_t>(bytesRead)))
			{
				break;
			}
		}

		lines.Finish();

		// Like _pclose: stop reading, then wait for the process to exit
		close(readPipe);
		outExitCode = Spawn::Wait(pid);
		return true;
	}

	ERunResult Run(const std::string& program, const std::vector<std::string>& arguments, const RunOptions& options, const OutputLineSink& onOutputLine, const StopQuery& shouldStop, int& outExitCode)
	{
		int pipeEnds[2];
		if (pipe2(pipeEnds, O_CLOEXEC) != 0)
		{
			return ERunResult::NotStarted;
		}

		const int readPipe = pipeEnds[0];
		const int writePipe = pipeEnds[1];

		Spawn::Options spawnOptions;
		spawnOptions.ErrorFd = Spawn::k_discardOutput;
		spawnOptions.bNewSession = true;
		spawnOptions.Environment = options.Environment;

		const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + options.Timeout;
		const pid_t pid = Spawn::Start(program, arguments, writePipe, spawnOptions);
		// Closed here so the read below ends once the child (and anything it started) exits
		close(writePipe);
		if (pid == -1)
		{
			close(readPipe);
			return ERunResult::NotStarted;
		}

		// How long a wait for output goes before shouldStop is asked again
		constexpr long long k_stopQueryIntervalMs = 20;

		OutputLines lines(onOutputLine, shouldStop);
		char buffer[2048];
		ERunResult endedBy = ERunResult::Exited;
		while (true)
		{
			if (shouldStop())
			{
				endedBy = ERunResult::Stopped;
				break;
			}

			const long long remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
			if (remainingMs <= 0)
			{
				endedBy = ERunResult::TimedOut;
				break;
			}

			pollfd readable = { readPipe, POLLIN, 0 };
			const int ready = poll(&readable, 1, static_cast<int>(std::min(remainingMs, k_stopQueryIntervalMs)));
			if (ready < 0 && errno == EINTR)
			{
				continue;
			}

			if (ready < 0)
			{
				break;
			}

			if (ready == 0)
			{
				// shouldStop and the deadline, asked at the top
				continue;
			}

			const ssize_t bytesRead = read(readPipe, buffer, sizeof(buffer));
			if (bytesRead < 0 && errno == EINTR)
			{
				continue;
			}

			if (bytesRead <= 0)
			{
				break;
			}

			if (!lines.Append(buffer, static_cast<size_t>(bytesRead)))
			{
				endedBy = ERunResult::Stopped;
				break;
			}
		}

		close(readPipe);

		// It may have closed its output and still be running
		if (endedBy == ERunResult::Exited)
		{
			if (Spawn::WaitUntil(pid, deadline, outExitCode))
			{
				lines.Finish();
				return ERunResult::Exited;
			}

			endedBy = ERunResult::TimedOut;
		}

		// It leads its own process group (Spawn::Options::bNewSession), so this ends what it started too
		kill(-pid, SIGKILL);
		Spawn::Wait(pid);
		return endedBy;
	}

	bool Start(const std::string& executableAbsolutePath, const std::vector<std::string>& arguments)
	{
		// Each argument reaches the program whole, so none needs quoting
		const pid_t pid = Spawn::Start(executableAbsolutePath, arguments, Spawn::k_inheritOutput);
		if (pid == -1)
		{
			return false;
		}

		// It runs on after this returns
		Spawn::WaitInBackground(pid);
		return true;
	}
}
