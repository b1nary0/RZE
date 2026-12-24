#pragma once

#include <Utils/Functor.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// This program's path, and running others. Per platform: Utils/Platform/<platform>/Process<platform>.cpp; what every
// platform shares (OutputLines) is in Utils/Platform/Process.cpp.
namespace Process
{
	// The running executable's full path (found once, then kept)
	const std::string& GetExecutablePath();

	// Sets outValue to the environment variable's value and returns true, or returns false, leaving outValue as it was,
	// if it isn't set. Not named GetEnvironmentVariable, which Windows.h defines as a macro.
	bool FindEnvironmentVariable(const std::string& name, std::string& outValue);

	using OutputLineSink = Functor<void, const std::string&>;
	using StopQuery = Functor<bool>;

	// A program's output split into lines as it's read, for RunScript and Run on each platform
	class OutputLines
	{
	public:
		// Both are kept by reference: they must outlast this
		OutputLines(const OutputLineSink& onOutputLine, const StopQuery& shouldStop);

		// Adds what was read, and passes each line it completes to onOutputLine, without its newline ("\n" or
		// "\r\n"). Asks shouldStop after each line, and returns false once it says true; what's left is dropped then.
		bool Append(const char* data, size_t size);
		// Passes on what's left after the last newline, if anything, once the output has ended
		void Finish();

	private:
		void Forward(size_t start, size_t end) const;

	private:
		const OutputLineSink& m_onOutputLine;
		const StopQuery& m_shouldStop;
		std::string m_pending;
	};

	// Runs a script (Platform::k_buildGameScript is one) on the calling thread with no console window, and passes each
	// line of its stdout and stderr, without the trailing newline, to onOutputLine. Stops reading once shouldStop
	// returns true (asked after each line), then waits for the script to exit and sets outExitCode. Returns false if
	// it couldn't be started.
	bool RunScript(const std::string& scriptAbsolutePath, const OutputLineSink& onOutputLine, const StopQuery& shouldStop, int& outExitCode);

	// For Run
	struct RunOptions
	{
		// Set in the program's environment on top of ours, replacing any of ours with the same name. An empty value
		// sets the variable to an empty string.
		std::vector<std::pair<std::string, std::string>> Environment;
		// How long the program may run before it's killed, with everything it started
		std::chrono::milliseconds Timeout = std::chrono::milliseconds(10000);
	};

	enum class ERunResult
	{
		// It ran to the end, and outExitCode is its exit code
		Exited,
		// It couldn't be started, e.g. it isn't on PATH
		NotStarted,
		// It was still running at the timeout and was killed
		TimedOut,
		// shouldStop returned true while it ran, and it was killed
		Stopped
	};

	// Runs program (looked up on PATH unless it's a path) with arguments on the calling thread, with no console window
	// and no terminal to prompt on, and waits for it. Passes each line of its stdout, without the trailing newline, to
	// onOutputLine; its stderr is discarded. Asks shouldStop every few milliseconds while it waits. An argument may hold
	// spaces.
	ERunResult Run(const std::string& program, const std::vector<std::string>& arguments, const RunOptions& options, const OutputLineSink& onOutputLine, const StopQuery& shouldStop, int& outExitCode);

	// Starts an executable with arguments, without waiting for it. An argument may hold spaces. Returns false if it
	// couldn't be started.
	bool Start(const std::string& executableAbsolutePath, const std::vector<std::string>& arguments);
}
