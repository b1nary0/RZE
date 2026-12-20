#pragma once

// Starting and waiting on child processes, for the Linux Process and Shell. Linux only.

#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include <sys/types.h>

namespace Spawn
{
	// Where a child's stdout and stderr go, besides a file descriptor of ours
	constexpr int k_inheritOutput = -1; // Where ours go
	constexpr int k_discardOutput = -2; // Nowhere (/dev/null)

	// Where a child's stderr goes, besides k_discardOutput and a file descriptor of ours
	constexpr int k_sameAsOutput = -3; // Where its stdout goes

	// How Start sets a child up, past the defaults
	struct Options
	{
		// Where its stderr goes
		int ErrorFd = k_sameAsOutput;
		// Variables set on top of our environment, name then value, replacing any of ours with the same name
		std::vector<std::pair<std::string, std::string>> Environment;
		// Starts it in a session of its own, so it has no controlling terminal to prompt on, and leads a process group
		// of its own: kill(-pid, ...) then reaches whatever it started too
		bool bNewSession = false;
	};

	// Starts program with arguments, without waiting for it. program is looked up on PATH unless it's a path. Its stdin
	// is /dev/null, and its stdout goes to outputFd. Returns its pid, or -1 if it couldn't be started.
	pid_t Start(const std::string& program, const std::vector<std::string>& arguments, int outputFd, const Options& options = Options());

	// Waits for a child to exit. Returns its exit code, 128 plus the signal's number if a signal ended it (as shells
	// report it), or -1 if it can't be waited on.
	int Wait(pid_t pid);

	// Waits for a child to exit, until deadline. True once it has, with outExitCode as Wait returns it; false if it's
	// still running at deadline.
	bool WaitUntil(pid_t pid, std::chrono::steady_clock::time_point deadline, int& outExitCode);

	// Waits for a child on a thread of its own. An exited child stays a zombie until it's waited on, so a child that's
	// left to run needs this.
	void WaitInBackground(pid_t pid);
}
