#include "ArgumentParser.h"
#include "SampleOptions.h"
#include "Converter.h"
#include "File.h"
#include "Folder.h"
#include "FolderWatcher.h"
#include "Generator.h"
#include "Logger.h"

#include <chrono>
#include <condition_variable>
#include <expected>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>

using namespace Utilities;

namespace
{
	auto create_file(const std::filesystem::path& path) -> std::expected<void, std::string>
	{
		File file;
		auto opened = file.open(path.string(), std::ios::out | std::ios::binary | std::ios::trunc);
		if (!opened)
		{
			return opened;
		}
		auto written = file.write_bytes(Converter::to_array("compressed_bytes"));
		file.close();
		if (written)
		{
			Logger::handle().write(LogTypes::Information, std::format("create temp file: {}", path.string()));
		}
		return written;
	}

	auto watch_files(const std::filesystem::path& root) -> std::expected<void, std::string>
	{
		const auto nested = root / "test_folder";
		auto created = Folder().create_folder(nested.string());
		if (!created)
		{
			return created;
		}
		Logger::handle().write(LogTypes::Information, std::format("create sub temp directory: {}", nested.string()));

		std::mutex mutex;
		std::condition_variable changed;
		bool root_added = false;
		bool nested_added = false;
		auto& watcher = FolderWatcher::handle();
		watcher.set_callback(
			[&](const std::string& dir, const std::string& filename, efsw::Action action, const std::string&)
			{
				if (action != efsw::Actions::Add)
				{
					return;
				}
				Logger::handle().write(LogTypes::Information, std::format("{} has added on {}", filename, dir));
				const auto path = (std::filesystem::path(dir) / filename).lexically_normal();
				if (path.filename() == "test.json")
				{
					std::scoped_lock lock(mutex);
					root_added |= path.parent_path().filename() == root.filename();
					nested_added |= path.parent_path().filename() == nested.filename();
					changed.notify_one();
				}
			});
		watcher.start({ { root.string(), true } });

		auto result = create_file(root / "test.json");
		if (result)
		{
			result = create_file(nested / "test.json");
		}
		if (result)
		{
			std::unique_lock lock(mutex);
			if (!changed.wait_for(lock, std::chrono::seconds(5), [&]() { return root_added && nested_added; }))
			{
				result = std::unexpected("timed out waiting for both test.json creation events");
			}
		}
		watcher.stop();
		watcher.set_callback(nullptr);
		return result;
	}
} // namespace

auto main(int32_t argc, char* argv[]) -> int32_t
{
	ArgumentParser arguments(argc, argv);
	auto file = LogTypes::None;
	auto console = LogTypes::Information;
	if (!Samples::parse_log_levels(arguments, console, file))
	{
		return 1;
	}
	auto& logger = Logger::handle();
	logger.file_mode(file);
	logger.console_mode(console);
	logger.log_root(arguments.program_folder());
	logger.start("FolderWatcherSample");

	std::error_code error;
	const auto root = std::filesystem::temp_directory_path(error) / ("test_folder_for_watcher_" + Generator::guid());
	Folder folder;
	std::expected<void, std::string> result;
	if (error)
	{
		result = std::unexpected(error.message());
	}
	else
	{
		result = folder.create_folder(root.string());
		if (result)
		{
			logger.write(LogTypes::Information, std::format("create temp directory: {}", root.string()));
			result = watch_files(root);
			auto removed = folder.delete_folder(root.string());
			if (result && !removed)
			{
				result = removed;
			}
		}
	}
	if (!result)
	{
		logger.write(LogTypes::Error, result.error());
	}

	logger.stop();
	Logger::destroy();
	return result ? 0 : 1;
}
