#include <doctest/doctest.h>

#include <EngineCore/Version.h>

#include <cctype>
#include <string>

TEST_CASE("The version string is its three numbers as MAJOR.MINOR.PATCH and shows with a v")
{
	const std::string& version = Version::GetString();
	CHECK(version == std::to_string(Version::GetMajor()) + "." + std::to_string(Version::GetMinor()) + "." + std::to_string(Version::GetPatch()));

	// Digits and two dots, none at either end or side by side: what CI's artifact names expect
	int dots = 0;
	char previous = '.';
	for (const char c : version)
	{
		CHECK((std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && previous != '.')));
		dots += c == '.' ? 1 : 0;
		previous = c;
	}
	CHECK(dots == 2);
	CHECK(previous != '.');

	CHECK(Version::GetDisplayString() == "v" + version);
}
