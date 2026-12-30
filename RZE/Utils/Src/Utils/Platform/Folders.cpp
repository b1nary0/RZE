#include <Utils/Platform/Folders.h>

#include <Utils/StringUtils.h>

#include <algorithm>
#include <filesystem>

namespace Folders
{
	std::vector<Filepath> ListSubfolders(const Filepath& folder)
	{
		std::vector<std::string> names;

		std::error_code error;
		std::filesystem::directory_iterator iterator(folder.GetAbsolutePath(), error);
		if (error)
		{
			return {};
		}

		for (const std::filesystem::directory_entry& item : iterator)
		{
			if (item.is_directory(error))
			{
				names.push_back(item.path().filename().string());
			}
		}

		std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b)
			{
				return StringUtils::ToLower(a) < StringUtils::ToLower(b);
			});

		std::vector<Filepath> subfolders;
		for (const std::string& name : names)
		{
			subfolders.emplace_back(folder.GetRelativePath() + "/" + name);
		}
		return subfolders;
	}

	std::vector<Filepath> FindFiles(const Filepath& folder, const std::string& extension)
	{
		std::vector<std::string> relativePaths;

		std::error_code error;
		const std::filesystem::path root(folder.GetAbsolutePath());
		std::filesystem::recursive_directory_iterator iterator(root, error);
		if (error)
		{
			return {};
		}

		for (const std::filesystem::directory_entry& item : iterator)
		{
			if (item.is_regular_file(error) && StringUtils::EqualsIgnoringCase(item.path().extension().string(), extension))
			{
				relativePaths.push_back(std::filesystem::relative(item.path(), root, error).generic_string());
			}
		}

		std::sort(relativePaths.begin(), relativePaths.end(), [](const std::string& a, const std::string& b)
			{
				return StringUtils::ToLower(a) < StringUtils::ToLower(b);
			});

		std::vector<Filepath> files;
		for (const std::string& relativePath : relativePaths)
		{
			files.emplace_back(folder.GetRelativePath() + "/" + relativePath);
		}
		return files;
	}

	bool IsBiggerThan(const Filepath& path, U64 limit)
	{
		std::error_code error;
		const std::filesystem::path root(path.GetAbsolutePath());
		if (!std::filesystem::is_directory(root, error))
		{
			const U64 size = std::filesystem::file_size(root, error);
			return !error && size > limit;
		}

		U64 total = 0;
		std::filesystem::recursive_directory_iterator item(root, std::filesystem::directory_options::skip_permission_denied, error);
		while (!error && item != std::filesystem::recursive_directory_iterator())
		{
			std::error_code sizeError;
			if (item->is_regular_file(sizeError))
			{
				const U64 size = item->file_size(sizeError);
				total += sizeError ? 0 : size;
				if (total > limit)
				{
					return true;
				}
			}
			item.increment(error);
		}
		return false;
	}
}
