#include "JobPool.h"

#include "File.h"
#include "Job.h"
#include "Logger.h"

#include <algorithm>
#include <array>
#include <expected>
#include <string_view>
#include <format>

#include <filesystem>

using namespace Utilities;

namespace Thread
{
	namespace
	{
		constexpr size_t MAX_QUEUE_LOW = 4096;
		constexpr std::array<std::string_view, 4> backup_extensions{ ".top", ".high", ".normal", ".low" };

		auto discard_jobs(const std::deque<std::shared_ptr<Job>>& jobs) -> void
		{
			for (const auto& job : jobs)
			{
				job->job_pool(nullptr);
				job->destroy();
			}
		}
	}

	JobPool::JobPool(const std::string& title) : job_pool_title_(title), lock_condition_(false) {}

	JobPool::~JobPool(void) { discard_queued(true); }

	auto JobPool::get_ptr(void) -> std::shared_ptr<JobPool> { return shared_from_this(); }

	auto JobPool::clear(void) -> void { discard_queued(false); }

	auto JobPool::discard_queued(bool lock_new_jobs) -> void
	{
		// Releasing a callback capture can re-enter the pool.
		decltype(job_queues_) discarded;
		{
			std::scoped_lock lock(mutex_);
			if (lock_new_jobs)
			{
				lock_condition_ = true;
			}
			discarded.swap(job_queues_);
		}

		for (const auto& [priority, queue] : discarded)
		{
			discard_jobs(queue);
		}
	}

	auto JobPool::clear(JobPriorities priority) -> void { discard_queue(extract_queue(priority)); }

	auto JobPool::extract_queue(JobPriorities priority) -> JobQueues::node_type
	{
		std::scoped_lock lock(mutex_);
		return job_queues_.extract(priority);
	}

	auto JobPool::discard_queue(JobQueues::node_type discarded) -> void
	{
		if (!discarded.empty())
		{
			discard_jobs(discarded.mapped());
		}
	}

	auto JobPool::uncompleted_jobs(const std::string& backup_folder) -> std::vector<std::vector<uint8_t>>
	{
		std::vector<std::vector<uint8_t>> result;
		std::error_code error;
		std::filesystem::directory_iterator entry(backup_folder, error);
		for (; !error && entry != std::filesystem::directory_iterator{}; entry.increment(error))
		{
			const auto& path = entry->path();
			std::error_code file_error;
			if (!std::ranges::contains(backup_extensions, path.extension().string()) || !std::filesystem::is_regular_file(entry->symlink_status(file_error)))
			{
				continue;
			}

			File source;
			if (auto opened = source.open(path.string(), std::ios::in | std::ios::binary, std::locale{}); !opened)
			{
				Logger::handle().write(LogTypes::Error, opened.error());
				continue;
			}
			auto data = source.read_bytes();
			source.close();
			if (!data)
			{
				Logger::handle().write(LogTypes::Error, data.error());
				continue;
			}

			result.push_back(std::move(*data));
			std::filesystem::remove(path, file_error);
			if (file_error)
			{
				Logger::handle().write(LogTypes::Error, std::format("cannot remove job file {}: {}", path.string(), file_error.message()));
			}
		}
		if (error)
		{
			Logger::handle().write(LogTypes::Debug, std::format("cannot list job folder {}: {}", backup_folder, error.message()));
		}
		return result;
	}

	auto JobPool::push(std::shared_ptr<Job> job) -> std::expected<void, std::string>
	{
		if (job == nullptr)
		{
			return std::unexpected("cannot push empty job");
		}

		std::unique_lock lock(mutex_);
		if (lock_condition_)
		{
			return std::unexpected("the system is locked and new tasks cannot be created");
		}

		const auto priority = job->priority();
		auto& queue = job_queues_[priority];
		if (priority == JobPriorities::Low && queue.size() >= MAX_QUEUE_LOW)
		{
			return std::unexpected("backpressure: low-priority queue is full");
		}

		job->job_pool(get_ptr());
		queue.push_back(job);

		Logger::handle().write(LogTypes::Parameter, std::format("contained job : {} [ {} ]", job->title(), priority_string(job->priority())));

		auto callback = notify_callback_;
		lock.unlock();

		if (callback)
		{
			callback(priority);
		}

		return {};
	}

	auto JobPool::pop(const std::vector<JobPriorities>& priorities) -> std::shared_ptr<Job>
	{
		if (priorities.empty())
		{
			Logger::handle().write(LogTypes::Warning, "cannot pop a job by empty priorities");

			return nullptr;
		}

		std::scoped_lock<std::mutex> lock(mutex_);

		for (const auto& priority : priorities)
		{
			auto iter = job_queues_.find(priority);
			if (iter == job_queues_.end() || iter->second.empty())
			{
				continue;
			}

			std::shared_ptr<Job> result = iter->second.front();
			if (result == nullptr)
			{
				continue;
			}

			iter->second.pop_front();

			Logger::handle().write(LogTypes::Parameter,
								   std::format("consumed job : {} [ {} ] for {}", result->title(), priority_string(result->priority()), priority_string(priorities)));

			return result;
		}

		Logger::handle().write(LogTypes::Sequence, std::format("there is no pop job by priorities : {}", priority_string(priorities)));

		return nullptr;
	}

	auto JobPool::notify_callback(const std::function<void(JobPriorities)>& callback) -> void
	{
		auto replacement = callback;
		std::scoped_lock lock(mutex_);
		notify_callback_.swap(replacement);
	}

	auto JobPool::job_pool_title(const std::string& title) -> void
	{
		std::scoped_lock lock(mutex_);
		job_pool_title_ = title;
	}

	const std::string JobPool::job_pool_title(void)
	{
		std::scoped_lock lock(mutex_);
		return job_pool_title_;
	}

	auto JobPool::job_count(const std::vector<JobPriorities>& priorities) -> const size_t
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		if (priorities.empty())
		{
			size_t count = 0;

			for (auto& current : job_queues_)
			{
				count += current.second.size();
			}

			return count;
		}

		size_t count = 0;
		for (auto& priority : priorities)
		{
			auto iter = job_queues_.find(priority);
			if (iter == job_queues_.end())
			{
				continue;
			}

			count += iter->second.size();
		}

		return count;
	}

	auto JobPool::lock(bool condition) -> void
	{
		std::scoped_lock lock(mutex_);
		lock_condition_ = condition;
	}

	auto JobPool::lock(void) -> const bool
	{
		std::scoped_lock lock(mutex_);
		return lock_condition_;
	}
} // namespace Thread
