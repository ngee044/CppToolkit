#include "Folder.h"

#include "File.h"
#include "Combiner.h"
#include "Converter.h"

#include <algorithm>
#include <filesystem>

namespace Utilities
{
	Folder::Folder(void) {}

	Folder::~Folder(void) {}

	auto Folder::create_folder(const std::string& target_path) -> std::expected<void, std::string>
	{
		if (target_path.empty())
		{
			return std::unexpected("target path is empty");
		}

		std::filesystem::path target(target_path);
		if (std::filesystem::exists(target))
		{
			return std::unexpected("target folder already exists");
		}

		std::error_code error_code;
		if (!std::filesystem::create_directories(target, error_code))
		{
			return std::unexpected(error_code.message());
		}

		return {};
	}

	auto Folder::delete_folder(const std::string& target_path) -> std::expected<void, std::string>
	{
		if (target_path.empty())
		{
			return std::unexpected("target path is empty");
		}

		std::filesystem::path target(target_path);
		if (!std::filesystem::exists(target))
		{
			return std::unexpected("there is no target folder");
		}

		std::error_code error_code;
		auto deleted_count = std::filesystem::remove_all(target, error_code);
		if (deleted_count == 0)
		{
			return std::unexpected(error_code.message());
		}

		return {};
	}

	auto Folder::get_folders(const std::string& target_path, bool search_sub_folder) -> std::expected<std::vector<std::string>, std::string>
	{
		std::vector<std::string> result;

		if (target_path.empty())
		{
			return std::unexpected("target path is empty");
		}

		std::filesystem::path target(target_path);
		if (!std::filesystem::exists(target))
		{
			return std::unexpected("there is no target folder");
		}

		std::filesystem::directory_iterator iterator(target);
		for (const auto& entry : iterator)
		{
			if (!std::filesystem::is_directory(entry))
			{
				continue;
			}

			result.push_back(entry.path().string());

			if (search_sub_folder)
			{
				auto sub_folders = get_folders(entry.path().string(), search_sub_folder);
				if (!sub_folders.has_value())
				{
					continue;
				}

				auto target_folders = sub_folders.value();
				result.insert(result.end(), target_folders.begin(), target_folders.end());
			}
		}

		return result;
	}

	auto Folder::get_files(const std::string& target_path, bool search_sub_folder, const std::vector<std::string>& extensions)
		-> std::expected<std::vector<std::string>, std::string>
	{
		std::vector<std::string> result;

		if (target_path.empty())
		{
			return std::unexpected("target path is empty");
		}

		std::filesystem::path target(target_path);
		if (!std::filesystem::exists(target))
		{
			return std::unexpected("there is no target folder");
		}

		std::filesystem::directory_iterator iterator(target);
		for (const auto& entry : iterator)
		{
			if (std::filesystem::is_directory(entry) && search_sub_folder)
			{
				auto sub_folders = get_files(entry.path().string(), search_sub_folder, extensions);
				if (!sub_folders.has_value())
				{
					continue;
				}

				auto target_folders = sub_folders.value();
				result.insert(result.end(), target_folders.begin(), target_folders.end());

				continue;
			}

			if (!std::filesystem::is_regular_file(entry))
			{
				continue;
			}

			auto ext = entry.path().extension().string();
			if (extensions.empty() || std::find(extensions.begin(), extensions.end(), ext) != extensions.end()
				|| (!ext.empty() && ext[0] == '.' && std::find(extensions.begin(), extensions.end(), ext.substr(1)) != extensions.end()))
			{
				result.push_back(entry.path().string());
			}
		}

		return result;
	}

	auto Folder::compression(const std::string& target_path,
							 const std::string& source_path,
							 bool search_sub_folder,
							 const std::vector<std::string>& extensions,
							 uint16_t block_bytes) -> std::expected<void, std::string>
	{
		Folder folder;
		auto search_files = folder.get_files(source_path, search_sub_folder, extensions);
		if (!search_files.has_value())
		{
			return std::unexpected(search_files.error());
		}

		File target_file;
		auto open_result2 = target_file.open(target_path, std::ios::out | std::ios::binary | std::ios::trunc);
		if (!open_result2)
		{
			return std::unexpected(open_result2.error());
		}

		for (const auto& search_file : search_files.value())
		{
			File source;
			auto open_result = source.open(search_file, std::ios::in | std::ios::binary);
			if (!open_result)
			{
				return std::unexpected(open_result.error());
			}

			auto read_data = source.read_bytes();
			if (!read_data)
			{
				source.close();
				return std::unexpected(read_data.error());
			}
			source.close();

			std::vector<uint8_t> source_data;
			std::filesystem::path new_path(search_file);
			Combiner::append(source_data, Converter::to_array(new_path.lexically_relative(source_path).string()));
			Combiner::append(source_data, read_data.value());
			std::reverse(source_data.begin(), source_data.end());

			size_t temp;
			const int32_t size = sizeof(size_t);
			temp = source_data.size();

			auto write_result = target_file.write_bytes((uint8_t*)&temp, size);
			if (!write_result)
			{
				target_file.close();
				return std::unexpected(write_result.error());
			}

			auto write_result2 = target_file.write_bytes(source_data);
			if (!write_result2)
			{
				target_file.close();
				return std::unexpected(write_result2.error());
			}
		}

		target_file.close();

		return {};
	}

	auto Folder::decompression(const std::string& target_path, const std::string& source_path, uint16_t block_bytes) -> std::expected<void, std::string>
	{
		File source;
		auto open_result = source.open(source_path, std::ios::in | std::ios::binary);
		if (!open_result)
		{
			return std::unexpected(open_result.error());
		}

		auto read_data = source.read_bytes();
		if (!read_data)
		{
			source.close();
			return std::unexpected(read_data.error());
		}
		source.close();

		std::error_code error;
		std::filesystem::create_directories(target_path, error);
		if (error)
		{
			return std::unexpected(error.message());
		}

		const auto& source_data = read_data.value();

		size_t index = 0;
		while (index < source_data.size())
		{
			auto parsed_data = Combiner::divide(source_data, index);
			if (parsed_data.empty())
			{
				return std::unexpected("invalid archive entry");
			}

			size_t sub_index = 0;
			const auto file_path = Converter::to_string(Combiner::divide(parsed_data, sub_index));
			const auto data_offset = sub_index;
			auto file_data = Combiner::divide(parsed_data, sub_index);
			if (sub_index == data_offset || sub_index != parsed_data.size())
			{
				return std::unexpected("invalid archive file data");
			}

			const std::filesystem::path relative(file_path);
			if (file_path.find('\0') != std::string::npos || relative.has_root_path() || !relative.has_filename())
			{
				return std::unexpected("invalid archive file name");
			}
			std::filesystem::path new_path(target_path);
			for (const auto& part : relative)
			{
				if (part == "." || part == ".." || part.has_root_path())
				{
					return std::unexpected("invalid archive path component");
				}
				new_path /= part;
				// File::open creates missing parents. Never follow existing links from the archive path.
				const auto status = std::filesystem::symlink_status(new_path, error);
				if (status.type() == std::filesystem::file_type::not_found || std::filesystem::is_directory(status))
				{
					continue;
				}
				if (!std::filesystem::is_regular_file(status) || std::filesystem::hard_link_count(new_path, error) != 1)
				{
					return std::unexpected("invalid archive destination");
				}
			}

			File new_file;
			auto open_result2 = new_file.open(new_path.string(), std::ios::out | std::ios::binary | std::ios::trunc);
			if (!open_result2)
			{
				return std::unexpected(open_result2.error());
			}

			auto write_result = new_file.write_bytes(file_data);
			if (!write_result)
			{
				new_file.close();
				return std::unexpected(write_result.error());
			}
			new_file.close();
		}

		return {};
	}
}
