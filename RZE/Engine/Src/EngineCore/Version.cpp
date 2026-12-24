#include <EngineCore/Version.h>

#include <cctype>
#include <sstream>
#include <tuple>

namespace
{
	// The version's numbers live here for now, as the simplest place one compiled file and CI can both read. They'll
	// move to a better home eventually (e.g. a data file the build, the tools and CI share); Version's functions stay
	// as they are when they do.
	// Tools/version.py reads and writes these three lines (CI's artifact names, each landing's sync): keep each as
	// "constexpr int k_<part> = <number>;"
	constexpr int k_major = 0;
	constexpr int k_minor = 10;
	constexpr int k_patch = 4;

	// The longest number ParseSource reads, so it fits in an int
	constexpr size_t k_maxDigits = 9;

	// The number on a "constexpr int k_<part> = <number>;" line, after leading spaces and tabs. False if line isn't one.
	bool ParsePartLine(const std::string& line, const std::string& part, int& outValue)
	{
		const size_t start = line.find_first_not_of(" \t");
		const std::string prefix = "constexpr int k_" + part + " = ";
		if (start == std::string::npos || line.compare(start, prefix.size(), prefix) != 0)
		{
			return false;
		}

		const size_t digitsStart = start + prefix.size();
		size_t digitsEnd = digitsStart;
		while (digitsEnd < line.size() && std::isdigit(static_cast<unsigned char>(line[digitsEnd])))
		{
			++digitsEnd;
		}

		const size_t digitCount = digitsEnd - digitsStart;
		if (digitCount == 0 || digitCount > k_maxDigits || digitsEnd >= line.size() || line[digitsEnd] != ';')
		{
			return false;
		}

		outValue = std::stoi(line.substr(digitsStart, digitCount));
		return true;
	}
}

namespace Version
{
	bool operator==(const Number& left, const Number& right)
	{
		return std::tie(left.Major, left.Minor, left.Patch) == std::tie(right.Major, right.Minor, right.Patch);
	}

	bool operator<(const Number& left, const Number& right)
	{
		return std::tie(left.Major, left.Minor, left.Patch) < std::tie(right.Major, right.Minor, right.Patch);
	}

	std::string ToString(const Number& number)
	{
		return std::to_string(number.Major) + "." + std::to_string(number.Minor) + "." + std::to_string(number.Patch);
	}

	std::string ToDisplayString(const Number& number)
	{
		return "v" + ToString(number);
	}

	bool ParseSource(const std::string& versionSourceText, Number& outNumber)
	{
		Number number;
		int* const parts[] = { &number.Major, &number.Minor, &number.Patch };
		const char* const partNames[] = { "major", "minor", "patch" };
		int found[] = { 0, 0, 0 };

		std::istringstream lines(versionSourceText);
		std::string line;
		while (std::getline(lines, line))
		{
			for (size_t partIndex = 0; partIndex < 3; ++partIndex)
			{
				if (ParsePartLine(line, partNames[partIndex], *parts[partIndex]))
				{
					++found[partIndex];
				}
			}
		}

		if (found[0] != 1 || found[1] != 1 || found[2] != 1)
		{
			return false;
		}

		outNumber = number;
		return true;
	}

	Number GetNumber()
	{
		return Number{ k_major, k_minor, k_patch };
	}

	int GetMajor()
	{
		return k_major;
	}

	int GetMinor()
	{
		return k_minor;
	}

	int GetPatch()
	{
		return k_patch;
	}

	const std::string& GetString()
	{
		static const std::string s_string = ToString(GetNumber());
		return s_string;
	}

	const std::string& GetDisplayString()
	{
		static const std::string s_displayString = ToDisplayString(GetNumber());
		return s_displayString;
	}
}
