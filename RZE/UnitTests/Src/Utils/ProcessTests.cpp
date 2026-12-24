#include <doctest/doctest.h>

#include <Utils/Platform/Process.h>

#include <TestFolder.h>

#include <chrono>
#include <fstream>
#include <string>
#include <vector>

// Git runs these: it's on every machine that builds RZE, CI's included, on both platforms
namespace
{
	struct RunOutcome
	{
		Process::ERunResult Result = Process::ERunResult::NotStarted;
		int ExitCode = -1;
		std::vector<std::string> Lines;
	};

	RunOutcome Run(const std::string& program, const std::vector<std::string>& arguments, const Process::RunOptions& options = Process::RunOptions(), bool bStop = false)
	{
		RunOutcome outcome;
		outcome.Result = Process::Run(program, arguments, options,
			Process::OutputLineSink([&outcome](const std::string& line) { outcome.Lines.push_back(line); }),
			Process::StopQuery([bStop]() { return bStop; }),
			outcome.ExitCode);
		return outcome;
	}
}

TEST_CASE("Process::Run runs a program found on PATH and passes on its stdout's lines")
{
	const RunOutcome outcome = Run("git", { "--version" });
	REQUIRE(outcome.Result == Process::ERunResult::Exited);
	CHECK(outcome.ExitCode == 0);
	REQUIRE(outcome.Lines.size() == 1);
	CHECK(outcome.Lines[0].rfind("git version ", 0) == 0);
}

TEST_CASE("Process::Run discards stderr and keeps the exit code")
{
	// Git writes its usage to stderr and exits with 129
	const RunOutcome outcome = Run("git", { "--no-such-option" });
	REQUIRE(outcome.Result == Process::ERunResult::Exited);
	CHECK(outcome.ExitCode != 0);
	CHECK(outcome.Lines.empty());
}

TEST_CASE("Process::Run adds the environment variables it's given")
{
	// Git reads configuration from GIT_CONFIG_COUNT/KEY/VALUE, and an argument with a space stays whole
	Process::RunOptions options;
	options.Environment = { { "GIT_CONFIG_COUNT", "1" }, { "GIT_CONFIG_KEY_0", "rze.test" }, { "GIT_CONFIG_VALUE_0", "two words" } };
	const RunOutcome outcome = Run("git", { "config", "--get", "rze.test" }, options);
	REQUIRE(outcome.Result == Process::ERunResult::Exited);
	CHECK(outcome.ExitCode == 0);
	REQUIRE(outcome.Lines.size() == 1);
	CHECK(outcome.Lines[0] == "two words");
}

TEST_CASE("Process::Run says when a program couldn't be started")
{
	const RunOutcome outcome = Run("rze-no-such-program", {});
	CHECK(outcome.Result == Process::ERunResult::NotStarted);
}

TEST_CASE("Process::Run kills a program at the timeout, or once asked to stop")
{
	// A git alias that sleeps for 30 s in git's shell (Git for Windows brings one, with sleep): git starts it as a
	// child of its own, which the kill has to end too
	const std::vector<std::string> waitForever = { "-c", "alias.wait=!sleep 30", "wait" };

	Process::RunOptions options;
	options.Timeout = std::chrono::milliseconds(300);
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	const RunOutcome timedOut = Run("git", waitForever, options);
	CHECK(timedOut.Result == Process::ERunResult::TimedOut);
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));

	options.Timeout = std::chrono::seconds(30);
	const RunOutcome stopped = Run("git", waitForever, options, true);
	CHECK(stopped.Result == Process::ERunResult::Stopped);
}

TEST_CASE("Process::OutputLines passes on whole lines as they arrive, without their newlines, and the rest at the end")
{
	std::vector<std::string> lines;
	const Process::OutputLineSink sink([&lines](const std::string& line) { lines.push_back(line); });
	const Process::StopQuery neverStop([]() { return false; });
	Process::OutputLines output(sink, neverStop);

	const std::string first = "one\r\ntw";
	CHECK(output.Append(first.data(), first.size()));
	CHECK(lines == std::vector<std::string>{ "one" });

	const std::string second = "o\n\nthree";
	CHECK(output.Append(second.data(), second.size()));
	CHECK(lines == std::vector<std::string>{ "one", "two", "" });

	output.Finish();
	CHECK(lines == std::vector<std::string>{ "one", "two", "", "three" });
}

TEST_CASE("Process::OutputLines stops after the line that stopped it, and drops the rest")
{
	std::vector<std::string> lines;
	const Process::OutputLineSink sink([&lines](const std::string& line) { lines.push_back(line); });
	const Process::StopQuery stopAfterTwo([&lines]() { return lines.size() == 2; });
	Process::OutputLines output(sink, stopAfterTwo);

	const std::string text = "a\nb\nc\nd";
	CHECK_FALSE(output.Append(text.data(), text.size()));
	output.Finish();
	CHECK(lines == std::vector<std::string>{ "a", "b" });
}

namespace
{
	// A script that prints "one" to stdout, "two" to stderr and "three" to stdout, then exits with 3
	Filepath WriteThreeLineScript(const ScopedTestFolder& folder)
	{
#ifdef _WIN32
		const Filepath script = folder.GetFile("Lines.bat");
		std::ofstream(script.GetAbsolutePath(), std::ios::binary) << "@echo one\r\n@echo two>&2\r\n@echo three\r\n@exit /b 3\r\n";
#else
		const Filepath script = folder.GetFile("Lines.sh");
		std::ofstream(script.GetAbsolutePath(), std::ios::binary) << "echo one\necho two 1>&2\nprintf three\nexit 3\n";
#endif
		return script;
	}

	// The lines as one string, each in brackets, so a failed check prints them with their spaces and empty lines
	std::string BracketLines(const std::vector<std::string>& lines)
	{
		std::string text;
		for (const std::string& line : lines)
		{
			text += "[" + line + "]";
		}
		return text;
	}
}

TEST_CASE("Process::RunScript passes on its stdout and stderr lines and keeps the exit code, or stops reading when asked")
{
	const ScopedTestFolder folder("UnitTestsTemp_RunScript");
	const Filepath script = WriteThreeLineScript(folder);

	std::vector<std::string> lines;
	const Process::OutputLineSink sink([&lines](const std::string& line) { lines.push_back(line); });
	int exitCode = -1;
	REQUIRE(Process::RunScript(script.GetAbsolutePath(), sink, Process::StopQuery([]() { return false; }), exitCode));
	CHECK(BracketLines(lines) == "[one][two][three]");
	CHECK(exitCode == 3);

	lines.clear();
	REQUIRE(Process::RunScript(script.GetAbsolutePath(), sink, Process::StopQuery([&lines]() { return lines.size() == 1; }), exitCode));
	CHECK(BracketLines(lines) == "[one]");
}

TEST_CASE("FindEnvironmentVariable reads a variable that's set, and leaves the value alone for one that isn't")
{
	// PATH is set on every machine that runs the tests
	std::string path;
	CHECK(Process::FindEnvironmentVariable("PATH", path));
	CHECK_FALSE(path.empty());

	std::string value = "unchanged";
	CHECK_FALSE(Process::FindEnvironmentVariable("RZE_TEST_NO_SUCH_VARIABLE_1F3A", value));
	CHECK(value == "unchanged");
}
