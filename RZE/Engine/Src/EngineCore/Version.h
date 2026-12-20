#pragma once

#include <string>

// RZE's version, one for the whole repository (engine, RZEStudio, Game, tools): MAJOR.MINOR.PATCH. Each issue's commit
// bumps it by the issue's type (.claude/workflow/linear.md). The numbers live in Version.cpp, so a bump recompiles one
// file; CI reads them from there to name its artifacts.
namespace Version
{
	int GetMajor();
	int GetMinor();
	int GetPatch();

	// "0.9.0"
	const std::string& GetString();
	// "v0.9.0", as the log and the editor show it
	const std::string& GetDisplayString();
}
