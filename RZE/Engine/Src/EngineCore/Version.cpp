#include <EngineCore/Version.h>

namespace
{
	// The version's numbers live here for now, as the simplest place one compiled file and CI can both read. They'll
	// move to a better home eventually (e.g. a data file the build, the tools and CI share); Version's functions stay
	// as they are when they do.
	// CI reads these three lines (.github/scripts/read_version.py): keep each as "constexpr int k_<part> = <number>;"
	constexpr int k_major = 0;
	constexpr int k_minor = 9;
	constexpr int k_patch = 0;
}

namespace Version
{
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
		static const std::string s_string = std::to_string(k_major) + "." + std::to_string(k_minor) + "." + std::to_string(k_patch);
		return s_string;
	}

	const std::string& GetDisplayString()
	{
		static const std::string s_displayString = "v" + GetString();
		return s_displayString;
	}
}
