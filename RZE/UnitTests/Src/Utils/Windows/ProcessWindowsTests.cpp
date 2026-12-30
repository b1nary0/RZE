#include <doctest/doctest.h>

#include <Utils/Platform/Process.h>

#include <TestFolder.h>
#include <TestWait.h>

#include <filesystem>
#include <fstream>
#include <string>

#include <Windows.h>

// A child started by Process only gets the handles meant for it, whatever else is open and inheritable at the time
namespace
{
	// A pipe whose write end any child would inherit, like the one Process makes for another child's output. Its read
	// end says whether a child has it.
	class InheritablePipe
	{
	public:
		InheritablePipe()
		{
			SECURITY_ATTRIBUTES inheritable = {};
			inheritable.nLength = sizeof(inheritable);
			inheritable.bInheritHandle = TRUE;
			REQUIRE(CreatePipe(&m_readEnd, &m_writeEnd, &inheritable, 0));
			SetHandleInformation(m_readEnd, HANDLE_FLAG_INHERIT, 0);
		}

		~InheritablePipe()
		{
			CloseWriteEnd();
			CloseHandle(m_readEnd);
		}

		InheritablePipe(const InheritablePipe&) = delete;
		InheritablePipe& operator=(const InheritablePipe&) = delete;

	public:
		// Closes our own write end, so the pipe is only still open if a running child inherited it
		bool IsHeldByChild()
		{
			CloseWriteEnd();
			return PeekNamedPipe(m_readEnd, nullptr, 0, nullptr, nullptr, nullptr) != FALSE;
		}

	private:
		void CloseWriteEnd()
		{
			if (m_writeEnd != nullptr)
			{
				CloseHandle(m_writeEnd);
				m_writeEnd = nullptr;
			}
		}

	private:
		HANDLE m_readEnd = nullptr;
		HANDLE m_writeEnd = nullptr;
	};
}

TEST_CASE("Process::Run's child inherits only its own handles")
{
	InheritablePipe otherPipe;
	bool bChecked = false;
	bool bHeld = true;

	// Checked once the child has printed its line, while it sleeps. Then it's stopped.
	int exitCode = -1;
	const Process::ERunResult result = Process::Run("git", { "-c", "alias.wait=!echo ready; sleep 30", "wait" }, Process::RunOptions(),
		Process::OutputLineSink([&otherPipe, &bChecked, &bHeld](const std::string&)
			{
				bHeld = otherPipe.IsHeldByChild();
				bChecked = true;
			}),
		Process::StopQuery([&bChecked]() { return bChecked; }),
		exitCode);

	CHECK(result == Process::ERunResult::Stopped);
	REQUIRE(bChecked);
	CHECK_FALSE(bHeld);
}

TEST_CASE("Process::RunScript's child inherits only its own handles")
{
	const ScopedTestFolder folder("UnitTestsTemp_RunScriptHandles");
	const Filepath script = folder.GetFile("Wait.bat");
	// The ping takes a second, so the script is still running when its line is read
	std::ofstream(script.GetAbsolutePath(), std::ios::binary) << "@echo ready\r\n@ping -n 2 127.0.0.1 >nul\r\n";

	InheritablePipe otherPipe;
	bool bChecked = false;
	bool bHeld = true;

	int exitCode = -1;
	REQUIRE(Process::RunScript(script.GetAbsolutePath(),
		Process::OutputLineSink([&otherPipe, &bChecked, &bHeld](const std::string&)
			{
				bHeld = otherPipe.IsHeldByChild();
				bChecked = true;
			}),
		Process::StopQuery([]() { return false; }),
		exitCode));

	CHECK(exitCode == 0);
	REQUIRE(bChecked);
	CHECK_FALSE(bHeld);
}

TEST_CASE("Process::Start's child doesn't inherit other open handles")
{
	std::string commandInterpreter;
	REQUIRE(Process::FindEnvironmentVariable("ComSpec", commandInterpreter));

	// The child runs for a second after Start returns
	InheritablePipe otherPipe;
	REQUIRE(Process::Start(commandInterpreter, { "/c", "ping", "-n", "2", "127.0.0.1", ">nul" }));
	CHECK_FALSE(otherPipe.IsHeldByChild());
}

TEST_CASE("Process::Start passes on an argument with a space and an accented letter")
{
	std::string commandInterpreter;
	REQUIRE(Process::FindEnvironmentVariable("ComSpec", commandInterpreter));

	// The child makes a folder with the name it was given. The name is passed as RZE holds paths, in the system's code
	// page, and looked for as Windows holds them.
	const ScopedTestFolder folder("UnitTestsTemp_StartArguments");
	const std::filesystem::path made = std::filesystem::path(folder.Get().GetAbsolutePath()).make_preferred() / L"Caf\u00e9 scene";
	REQUIRE(Process::Start(commandInterpreter, { "/c", "mkdir", made.string() }));
	CHECK(WaitUntil([&made]() { return std::filesystem::is_directory(made); }));
}
