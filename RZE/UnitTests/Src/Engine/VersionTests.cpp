#include <doctest/doctest.h>

#include <EngineCore/Version.h>

#include <cctype>
#include <string>

namespace
{
	// Version.cpp as it's laid out, with CI's comment about the format in it
	const char* const k_versionSource =
		"namespace\n"
		"{\n"
		"\t// CI reads these three lines (.github/scripts/read_version.py): keep each as \"constexpr int k_<part> = <number>;\"\n"
		"\tconstexpr int k_major = 1;\n"
		"\tconstexpr int k_minor = 10;\n"
		"\tconstexpr int k_patch = 3;\n"
		"}\n";
}

TEST_CASE("Version::ParseSource reads the three numbers of a Version.cpp")
{
	Version::Number number;
	REQUIRE(Version::ParseSource(k_versionSource, number));
	CHECK(number.Major == 1);
	CHECK(number.Minor == 10);
	CHECK(number.Patch == 3);
}

TEST_CASE("Version::ParseSource reads a Version.cpp with Windows line endings")
{
	Version::Number number;
	REQUIRE(Version::ParseSource("constexpr int k_major = 0;\r\nconstexpr int k_minor = 9;\r\n    constexpr int k_patch = 2;\r\n", number));
	CHECK(number == Version::Number{ 0, 9, 2 });
}

TEST_CASE("Version::ParseSource fails when a part is missing, there twice, or not a number, and changes nothing")
{
	const Version::Number untouched{ 7, 7, 7 };
	Version::Number number = untouched;
	CHECK_FALSE(Version::ParseSource("", number));
	CHECK_FALSE(Version::ParseSource("constexpr int k_major = 0;\nconstexpr int k_minor = 9;\n", number));
	CHECK_FALSE(Version::ParseSource("constexpr int k_major = 0;\nconstexpr int k_minor = 9;\nconstexpr int k_patch = 0;\nconstexpr int k_patch = 1;\n", number));
	CHECK_FALSE(Version::ParseSource("constexpr int k_major = 0;\nconstexpr int k_minor = nine;\nconstexpr int k_patch = 0;\n", number));
	CHECK_FALSE(Version::ParseSource("constexpr int k_major = 0;\nconstexpr int k_minor = 9\nconstexpr int k_patch = 0;\n", number));
	CHECK_FALSE(Version::ParseSource("constexpr int k_major = 0;\nconstexpr int k_minor = 1234567890;\nconstexpr int k_patch = 0;\n", number));
	CHECK_FALSE(Version::ParseSource("constexpr int k_major = 0;\n// constexpr int k_minor = 9;\nconstexpr int k_patch = 0;\n", number));
	CHECK(number == untouched);
}

TEST_CASE("Version numbers compare part by part, as numbers")
{
	const Version::Number current{ 0, 9, 0 };
	CHECK(current < Version::Number{ 0, 10, 0 });
	CHECK(current < Version::Number{ 0, 9, 1 });
	CHECK(current < Version::Number{ 1, 0, 0 });
	CHECK_FALSE(current < current);
	CHECK(current == Version::Number{ 0, 9, 0 });
	CHECK(Version::Number{ 0, 8, 12 } < current);
	CHECK_FALSE(Version::Number{ 1, 0, 0 } < Version::Number{ 0, 99, 99 });
}

TEST_CASE("Version strings come from the numbers")
{
	CHECK(Version::ToString(Version::Number{ 0, 10, 0 }) == "0.10.0");
	CHECK(Version::ToDisplayString(Version::Number{ 2, 0, 7 }) == "v2.0.7");
	CHECK(Version::ToString(Version::GetNumber()) == Version::GetString());
}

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
