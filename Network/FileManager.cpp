#include "FileManager.h"

#include "Job.h"
#include "Logger.h"
#include "Converter.h"

#include <format>
#include <expected>

using namespace Thread;
using namespace Utilities;

namespace Network
{
	FileManager::FileManager(void) : thread_pool_(nullptr), callback_(nullptr) {}

	FileManager::~FileManager(void) {}

	auto FileManager::thread_pool(std::shared_ptr<ThreadPool> pool) -> void
	{
		std::scoped_lock lock(mutex_);
		thread_pool_.swap(pool);
		if (!thread_pool_)
		{
			file_conditions_.clear();
		}
	}

	auto FileManager::received_files_callback(
		const std::function<std::expected<void, std::string>(const std::vector<std::string>&, const std::vector<std::pair<std::string, std::string>>&)>& callback) -> void
	{
		callback_ = callback;
	}

	auto FileManager::start(const std::string& guid, size_t count) -> std::expected<void, std::string>
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		auto target = file_conditions_.find(guid);
		if (target != file_conditions_.end())
		{
			return std::unexpected(std::format("cannot make file manager due to same guid: {}", guid));
		}

		file_conditions_.emplace(guid, Transfer{ { count, {}, {} }, {} });

		return {};
	}

	auto FileManager::claim_file(const std::string& guid, size_t index) -> bool
	{
		std::scoped_lock lock(mutex_);
		auto target = file_conditions_.find(guid);
		return target != file_conditions_.end() && index < target->second.count && target->second.received_indices.insert(index).second;
	}

	auto FileManager::failure(const std::string& guid, const std::string& message) -> std::expected<void, std::string> { return record_result(guid, message, nullptr); }

	auto FileManager::success(const std::string& guid, const std::string& message, const std::string& temp_file_path) -> std::expected<void, std::string>
	{
		return record_result(guid, message, &temp_file_path);
	}

	auto FileManager::record_result(const std::string& guid, const std::string& message, const std::string* temp_file_path) -> std::expected<void, std::string>
	{
		std::unique_lock<std::mutex> lock(mutex_);

		auto target = file_conditions_.find(guid);
		if (target == file_conditions_.end())
		{
			return std::unexpected(std::format("cannot find same guid on file manager: {}", guid));
		}

		auto& transfer = target->second;
		if (transfer.complete())
		{
			return std::unexpected("file transfer already complete");
		}
		if (temp_file_path)
		{
			transfer.successes.data.emplace_back(message, *temp_file_path);
		}
		else
		{
			transfer.failures.data.push_back(message);
		}
		if (!transfer.complete())
		{
			return {};
		}
		lock.unlock();

		return check_condition(guid);
	}

	auto FileManager::check_condition(const std::string& guid) -> std::expected<void, std::string>
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		auto target = file_conditions_.find(guid);
		if (target == file_conditions_.end())
		{
			return std::unexpected(std::format("cannot find same guid on file manager: {}", guid));
		}

		if (!target->second.complete())
		{
			return {};
		}

		if (!thread_pool_)
		{
			file_conditions_.erase(target);
			return std::unexpected("file manager has no thread pool");
		}

		auto push_result = thread_pool_->push(std::make_shared<Job>(
			JobPriorities::Low, Converter::to_array(guid), std::bind(&FileManager::check_condition_callback, this, std::placeholders::_1), "check_condition_callback"));
		if (!push_result)
		{
			file_conditions_.erase(target);
			return std::unexpected(push_result.error());
		}
		return {};
	}

	auto FileManager::check_condition_callback(const std::vector<uint8_t>& guid) -> std::expected<void, std::string>
	{
		std::unique_lock<std::mutex> lock(mutex_);

		auto key = Converter::to_string(guid);

		auto target = file_conditions_.find(key);
		if (target == file_conditions_.end())
		{
			return std::unexpected(std::format("cannot find same guid on file manager: {}", key));
		}

		if (callback_ == nullptr)
		{
			file_conditions_.erase(target);

			return {};
		}

		auto failure_array = std::move(target->second.failures.data);
		auto success_array = std::move(target->second.successes.data);

		file_conditions_.erase(target);
		lock.unlock();

		return callback_(failure_array, success_array);
	}
}
