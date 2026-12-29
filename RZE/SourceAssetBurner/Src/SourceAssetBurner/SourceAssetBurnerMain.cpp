#include <SourceAssetBurner/Importers/AssimpSourceImporter.h>

#include <Utils/DebugUtils/Debug.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <string_view>

namespace
{
	// Source models the batch burn picks up
	bool IsSourceModel(const std::filesystem::path& path)
	{
		std::string extension = path.extension().string();
		std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		return extension == ".obj" || extension == ".fbx";
	}
}

// SourceAssetBurner [source] [-flushlog]
// Burns one source, or all of them without one. Exits with 1 if any source failed to import, so a build step running
// the burn fails with it.
int main(int argc, char* argv[])
{
	// Read here rather than with CmdLine, which would take a source after the flag as the flag's value
	const char* sourceArgument = nullptr;
	for (int argumentIndex = 1; argumentIndex < argc; ++argumentIndex)
	{
		if (std::string_view(argv[argumentIndex]) == "-flushlog")
		{
			// Into a file or a pipe, stdout holds back several KB, which a crash loses. Unbuffered, each logged line is
			// written at once. Line buffering isn't an option: MSVC treats it as full buffering.
			std::setvbuf(stdout, nullptr, _IONBF, 0);
		}
		else if (sourceArgument == nullptr)
		{
			sourceArgument = argv[argumentIndex];
		}
	}

	Filepath::SetDirectoryContext(EDirectoryContext::Source);
	if (sourceArgument == nullptr)
	{
		// Troll Assets/3D and BURN IT ALL
		// MUAHAHAHAHAHAHAHAHAHAHAHAHHAHA HAH AH AA
		size_t importedCount = 0;
		size_t failedCount = 0;
		Filepath assetsDir3D("Assets/3D/");
		for (const auto& dirEntry : std::filesystem::recursive_directory_iterator(assetsDir3D.GetAbsolutePath()))
		{
			std::string path = dirEntry.path().generic_string();
			if (dirEntry.is_regular_file() && IsSourceModel(dirEntry.path()))
			{
				size_t pos = path.find("Assets/");
				if (pos != std::string::npos)
				{
					path = path.substr(pos, path.size());
					Filepath fp(path);

					AssimpSourceImporter assimpImporter;
					if (assimpImporter.Import(fp))
					{
						++importedCount;
					}
					else
					{
						++failedCount;
					}
				}
			}
		}

		if (failedCount > 0)
		{
			RZE_LOG_ERROR_ARGS("SourceAssetBurner : %zu of %zu sources failed to import", failedCount, importedCount + failedCount);
			return 1;
		}

		RZE_LOG_ARGS("SourceAssetBurner : imported %zu sources", importedCount);
		return 0;
	}
	else
	{
		Filepath sourcePath(sourceArgument);

		if (!sourcePath.IsValid())
		{
			RZE_LOG_ERROR_ARGS("SourceAssetBurner : no source file at [%s]", sourceArgument);
			return 1;
		}

		AssimpSourceImporter assimpImporter;
		return assimpImporter.Import(sourcePath) ? 0 : 1;
	}
}