#pragma once

#include <string>

// RZE's version, one for the whole repository (engine, RZEStudio, Game, tools): MAJOR.MINOR.PATCH. A push bumps it,
// by the largest call among the commits it sends (Tools/version.py bump; the rule is in .claude/workflow/linear.md).
// The numbers live in Version.cpp, so a bump recompiles one file; CI and Tools/version.py read them from there.
namespace Version
{
	// A version's three numbers, compared part by part: 0.10.0 is newer than 0.9.0
	struct Number
	{
		int Major = 0;
		int Minor = 0;
		int Patch = 0;
	};

	bool operator==(const Number& left, const Number& right);
	bool operator<(const Number& left, const Number& right);

	// "0.9.0"
	std::string ToString(const Number& number);
	// "v0.9.0"
	std::string ToDisplayString(const Number& number);

	// Reads a version from the text of a Version.cpp, e.g. another checkout's or another branch's, by the rule CI uses
	// (.github/scripts/read_version.py): one line "constexpr int k_<part> = <number>;" for each part. False, with
	// outNumber left as it was, if a part's line is missing or there twice.
	bool ParseSource(const std::string& versionSourceText, Number& outNumber);

	// This build's
	Number GetNumber();

	int GetMajor();
	int GetMinor();
	int GetPatch();

	// "0.9.0"
	const std::string& GetString();
	// "v0.9.0", as the log and the editor show it
	const std::string& GetDisplayString();
}
