#include <Utils/Platform/Process.h>

#include <Utils/Platform/Windows/WideStrings.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cwchar>

#include <process.h>
#include <Windows.h>

namespace
{
	// One argument of a command line, quoted when it needs to be so the program's parser (CommandLineToArgvW's rules)
	// gets it back whole: backslashes only count before a quote
	std::wstring QuoteArgument(const std::wstring& argument)
	{
		if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
		{
			return argument;
		}

		std::wstring quoted = L"\"";
		size_t backslashes = 0;
		for (const wchar_t character : argument)
		{
			if (character == L'\\')
			{
				++backslashes;
				continue;
			}

			// Doubled before a quote, which is then escaped itself
			quoted.append(character == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
			backslashes = 0;
			quoted.push_back(character);
		}

		// Doubled before the closing quote
		quoted.append(backslashes * 2, L'\\');
		quoted.push_back(L'"');
		return quoted;
	}

	// Ours, less the variables extraEnvironment names (ignoring case, as Windows does), then extraEnvironment: one
	// "NAME=value" string after another, each ending in a null, and a null after the last
	std::wstring BuildEnvironmentBlock(const std::vector<std::pair<std::string, std::string>>& extraEnvironment)
	{
		std::vector<std::wstring> names;
		names.reserve(extraEnvironment.size());
		for (const std::pair<std::string, std::string>& variable : extraEnvironment)
		{
			names.push_back(Conversions::StringToWString(variable.first));
		}

		std::wstring block;
		wchar_t* const ours = GetEnvironmentStringsW();
		if (ours != nullptr)
		{
			for (const wchar_t* entry = ours; *entry != L'\0'; entry += std::wcslen(entry) + 1)
			{
				const std::wstring text(entry);
				// Some names start with '=' (e.g. "=C:", each drive's current folder), so the name ends at the next one
				const std::wstring name = text.substr(0, text.find(L'=', 1));
				const bool bReplaced = std::any_of(names.begin(), names.end(), [&name](const std::wstring& replacedName)
					{
						return _wcsicmp(name.c_str(), replacedName.c_str()) == 0;
					});
				if (!bReplaced)
				{
					block += text;
					block.push_back(L'\0');
				}
			}

			FreeEnvironmentStringsW(ours);
		}

		for (const std::pair<std::string, std::string>& variable : extraEnvironment)
		{
			block += Conversions::StringToWString(variable.first + "=" + variable.second);
			block.push_back(L'\0');
		}

		block.push_back(L'\0');
		return block;
	}
}

namespace Process
{
	const std::string& GetExecutablePath()
	{
		static const std::string s_executablePath = []()
			{
				char buffer[1024];
				GetModuleFileNameA(NULL, buffer, 1024);
				return std::string(buffer);
			}();
		return s_executablePath;
	}

	bool FindEnvironmentVariable(const std::string& name, std::string& outValue)
	{
		// Not getenv, which MSVC deprecates (C4996): _dupenv_s copies the value, so it stays valid if the environment
		// changes
		char* value = nullptr;
		size_t length = 0;
		if (_dupenv_s(&value, &length, name.c_str()) != 0 || value == nullptr)
		{
			return false;
		}
		outValue = value;
		free(value);
		return true;
	}

	// Not _popen: the editor has no console, so cmd would open a console window that takes focus.
	bool RunScript(const std::string& scriptAbsolutePath, const OutputLineSink& onOutputLine, const StopQuery& shouldStop, int& outExitCode)
	{
		SECURITY_ATTRIBUTES pipeAttributes = {};
		pipeAttributes.nLength = sizeof(pipeAttributes);
		pipeAttributes.bInheritHandle = TRUE;

		HANDLE readPipe = nullptr;
		HANDLE writePipe = nullptr;
		if (!CreatePipe(&readPipe, &writePipe, &pipeAttributes, 0))
		{
			return false;
		}
		// Only the child's end is inherited
		SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

		STARTUPINFOW startupInfo = {};
		startupInfo.cb = sizeof(startupInfo);
		startupInfo.dwFlags = STARTF_USESTDHANDLES;
		startupInfo.hStdInput = nullptr;
		startupInfo.hStdOutput = writePipe;
		startupInfo.hStdError = writePipe;

		// /s takes the outer quotes off, so a path with spaces stays one argument
		std::wstring commandLine = L"cmd.exe /s /c \"\"" + Conversions::StringToWString(scriptAbsolutePath) + L"\"\"";

		PROCESS_INFORMATION processInfo = {};
		const BOOL bStarted = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startupInfo, &processInfo);
		// Closed here so the read below ends once the child (and anything it started) exits
		CloseHandle(writePipe);
		if (!bStarted)
		{
			CloseHandle(readPipe);
			return false;
		}

		OutputLines lines(onOutputLine, shouldStop);
		char buffer[2048];
		DWORD bytesRead = 0;
		bool bStopped = false;
		while (!bStopped && ReadFile(readPipe, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0)
		{
			bStopped = !lines.Append(buffer, bytesRead);
		}

		lines.Finish();

		// Like _pclose: stop reading, then wait for the process to exit
		CloseHandle(readPipe);
		WaitForSingleObject(processInfo.hProcess, INFINITE);

		DWORD exitCode = 0;
		GetExitCodeProcess(processInfo.hProcess, &exitCode);
		CloseHandle(processInfo.hThread);
		CloseHandle(processInfo.hProcess);

		outExitCode = static_cast<int>(exitCode);
		return true;
	}

	ERunResult Run(const std::string& program, const std::vector<std::string>& arguments, const RunOptions& options, const OutputLineSink& onOutputLine, const StopQuery& shouldStop, int& outExitCode)
	{
		SECURITY_ATTRIBUTES inheritable = {};
		inheritable.nLength = sizeof(inheritable);
		inheritable.bInheritHandle = TRUE;

		HANDLE readPipe = nullptr;
		HANDLE writePipe = nullptr;
		if (!CreatePipe(&readPipe, &writePipe, &inheritable, 0))
		{
			return ERunResult::NotStarted;
		}

		// Only the child's end is inherited
		SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
		// Where its stderr goes
		HANDLE nullOutput = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, 0, nullptr);

		STARTUPINFOW startupInfo = {};
		startupInfo.cb = sizeof(startupInfo);
		startupInfo.dwFlags = STARTF_USESTDHANDLES;
		startupInfo.hStdInput = nullptr;
		startupInfo.hStdOutput = writePipe;
		startupInfo.hStdError = nullOutput != INVALID_HANDLE_VALUE ? nullOutput : nullptr;

		// With no application name, CreateProcessW looks the program up on PATH
		std::wstring commandLine = QuoteArgument(Conversions::StringToWString(program));
		for (const std::string& argument : arguments)
		{
			commandLine += L" " + QuoteArgument(Conversions::StringToWString(argument));
		}

		std::wstring environment;
		if (!options.Environment.empty())
		{
			environment = BuildEnvironmentBlock(options.Environment);
		}

		// Started suspended, so it's in the job (below) before it can start anything of its own
		const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + options.Timeout;
		PROCESS_INFORMATION processInfo = {};
		const DWORD creationFlags = CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT;
		const BOOL bStarted = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE, creationFlags,
			environment.empty() ? nullptr : environment.data(), nullptr, &startupInfo, &processInfo);
		// Closed here so the read below ends once the child (and anything it started) exits
		CloseHandle(writePipe);
		if (nullOutput != INVALID_HANDLE_VALUE)
		{
			CloseHandle(nullOutput);
		}

		if (!bStarted)
		{
			CloseHandle(readPipe);
			return ERunResult::NotStarted;
		}

		// Closing the job kills everything in it, so a timeout ends what the program started too
		HANDLE job = CreateJobObjectW(nullptr, nullptr);
		if (job != nullptr)
		{
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
			limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
			if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))
				|| !AssignProcessToJobObject(job, processInfo.hProcess))
			{
				CloseHandle(job);
				job = nullptr;
			}
		}

		ResumeThread(processInfo.hThread);

		// Peeked first, so a read never blocks past the deadline
		OutputLines lines(onOutputLine, shouldStop);
		char buffer[2048];
		ERunResult result = ERunResult::Exited;
		while (true)
		{
			if (shouldStop())
			{
				result = ERunResult::Stopped;
				break;
			}

			DWORD available = 0;
			if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr))
			{
				// Every writer has closed it
				break;
			}

			if (available > 0)
			{
				const DWORD toRead = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
				DWORD bytesRead = 0;
				if (!ReadFile(readPipe, buffer, toRead, &bytesRead, nullptr) || bytesRead == 0)
				{
					break;
				}

				if (!lines.Append(buffer, bytesRead))
				{
					result = ERunResult::Stopped;
					break;
				}
				continue;
			}

			if (std::chrono::steady_clock::now() >= deadline)
			{
				result = ERunResult::TimedOut;
				break;
			}

			Sleep(5);
		}

		CloseHandle(readPipe);

		if (result == ERunResult::Exited)
		{
			// It may have closed its output and still be running
			const long long remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
			const DWORD waitMs = remainingMs > 0 ? static_cast<DWORD>(remainingMs) : 0;
			if (WaitForSingleObject(processInfo.hProcess, waitMs) == WAIT_OBJECT_0)
			{
				DWORD exitCode = 0;
				GetExitCodeProcess(processInfo.hProcess, &exitCode);
				outExitCode = static_cast<int>(exitCode);
				lines.Finish();
			}
			else
			{
				result = ERunResult::TimedOut;
			}
		}

		if (result != ERunResult::Exited)
		{
			if (job != nullptr)
			{
				TerminateJobObject(job, 1);
			}
			else
			{
				TerminateProcess(processInfo.hProcess, 1);
			}

			WaitForSingleObject(processInfo.hProcess, INFINITE);
		}

		if (job != nullptr)
		{
			CloseHandle(job);
		}

		CloseHandle(processInfo.hThread);
		CloseHandle(processInfo.hProcess);
		return result;
	}

	bool Start(const std::string& executableAbsolutePath, const std::vector<std::string>& arguments)
	{
		// _spawnv joins its arguments with spaces into one command line, which the new process splits again, so each
		// is quoted to stay whole. The program's own path is its first argument.
		std::vector<std::string> quoted;
		quoted.reserve(arguments.size() + 1);
		quoted.push_back("\"" + executableAbsolutePath + "\"");
		for (const std::string& argument : arguments)
		{
			quoted.push_back("\"" + argument + "\"");
		}

		std::vector<const char*> argv;
		argv.reserve(quoted.size() + 1);
		for (const std::string& argument : quoted)
		{
			argv.push_back(argument.c_str());
		}
		argv.push_back(nullptr);

		return _spawnv(_P_NOWAIT, executableAbsolutePath.c_str(), argv.data()) != -1;
	}
}
