#include "ThreadWorker.h"

#include "Job.h"
#include "JobPool.h"
#include "Logger.h"

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

using namespace Utilities;

namespace Thread
{
	ThreadWorker::ThreadWorker(const std::vector<JobPriorities>& priorities, const std::string& worker_title)
		: thread_worker_title_(worker_title), priorities_(priorities)
	{
	}

	ThreadWorker::~ThreadWorker(void) = default;

	auto ThreadWorker::get_ptr(void) -> std::shared_ptr<ThreadWorker> { return shared_from_this(); }

	auto ThreadWorker::attach(const std::shared_ptr<JobPool>& pool, bool pause, std::string title) -> bool
	{
		std::scoped_lock lock(mutex_);
		if (detaching_ || stopping_ || thread_.joinable())
		{
			return false;
		}
		if (auto current = job_pool_.lock(); current && current != pool)
		{
			return false;
		}
		job_pool_ = pool;
		pause_ = pause;
		thread_worker_title_ = std::move(title);
		return true;
	}

	auto ThreadWorker::detach(void) -> void
	{
		std::scoped_lock lock(mutex_);
		job_pool_.reset();
		detaching_ = false;
		condition_.notify_one();
	}

	auto ThreadWorker::start(void) -> std::expected<void, std::string>
	{
		stop();
		if (auto result = launch(false); !result)
		{
			return std::unexpected(std::string(result.error()));
		}
		return {};
	}

	// Keep launch errors allocation-free until the pool has rolled back the started workers.
	auto ThreadWorker::launch(bool deferred) -> std::expected<void, std::string_view>
	{
		std::scoped_lock lock(mutex_);
		if (detaching_ || stopping_ || thread_.joinable())
		{
			return std::unexpected("worker is already running or stopping");
		}
		if (priorities_.empty())
		{
			return std::unexpected("cannot start by empty priorities");
		}

		try
		{
			deferred_ = deferred;
			thread_ = std::jthread([this](std::stop_token token) { run(token); });
		}
		catch (const std::system_error&)
		{
			return std::unexpected("cannot create worker thread");
		}
		catch (const std::bad_alloc&)
		{
			return std::unexpected("Failed to create thread instance.");
		}
		return {};
	}

	auto ThreadWorker::activate(void) -> void
	{
		std::scoped_lock lock(mutex_);
		deferred_ = false;
		condition_.notify_one();
	}

	auto ThreadWorker::request_stop(void) -> void
	{
		std::scoped_lock lock(mutex_);
		if (!stopping_)
		{
			thread_.request_stop();
		}
	}

	auto ThreadWorker::remove_priority(JobPriorities priority) -> bool
	{
		std::scoped_lock lock(mutex_);
		if (std::erase(priorities_, priority) == 0 || !priorities_.empty())
		{
			return false;
		}
		// Resetting priorities for reuse must not let this worker drain a replacement's jobs.
		detaching_ = true;
		return true;
	}

	auto ThreadWorker::pause(bool pause) -> void
	{
		std::scoped_lock lock(mutex_);
		pause_ = pause;
		if (!pause_)
		{
			condition_.notify_one();
		}
	}

	auto ThreadWorker::notify_one(JobPriorities target) -> void
	{
		std::scoped_lock lock(mutex_);
		if (!pause_ && std::ranges::contains(priorities_, target))
		{
			condition_.notify_one();
		}
	}

	auto ThreadWorker::stop(void) -> std::expected<void, std::string>
	{
		std::unique_lock lock(mutex_);
		if (stopping_ || !thread_.joinable())
		{
			return std::unexpected("Thread is not running.");
		}
		if (thread_.get_id() == std::this_thread::get_id())
		{
			return std::unexpected("cannot join the current worker");
		}

		stopping_ = true;
		lock.unlock();
		thread_.request_stop();
		thread_.join();
		lock.lock();
		stopping_ = false;
		return {};
	}

	auto ThreadWorker::job_pool(std::shared_ptr<JobPool> pool) -> void
	{
		std::scoped_lock lock(mutex_);
		if (detaching_)
		{
			return;
		}
		job_pool_ = pool;
		condition_.notify_one();
	}

	auto ThreadWorker::worker_title(const std::string& title) -> void
	{
		std::scoped_lock lock(mutex_);
		thread_worker_title_ = title;
	}

	auto ThreadWorker::worker_title(void) -> std::string
	{
		std::scoped_lock lock(mutex_);
		return thread_worker_title_;
	}

	auto ThreadWorker::priorities(void) -> std::vector<JobPriorities>
	{
		std::scoped_lock lock(mutex_);
		return priorities_;
	}

	auto ThreadWorker::priorities(const std::vector<JobPriorities>& priorities) -> void
	{
		std::scoped_lock lock(mutex_);
		priorities_ = priorities;
		condition_.notify_one();
	}

	auto ThreadWorker::run(std::stop_token stop) -> void
	{
		{
			std::unique_lock lock(mutex_);
			if (!condition_.wait(lock, stop, [this] { return !deferred_; }))
			{
				return;
			}
		}
		Logger::handle().write(LogTypes::Sequence, std::format("started thread for {}", worker_title()));
		while (true)
		{
			std::unique_lock lock(mutex_);
			condition_.wait(lock, stop,
							[this]
							{
								auto pool = job_pool_.lock();
								return !pool || (!pause_ && !priorities_.empty() && pool->job_count(priorities_) > 0);
							});

			auto pool = job_pool_.lock();
			if (detaching_ || !pool || priorities_.empty())
			{
				break;
			}

			// A graceful stop drains even a paused queue. The pool clears it first for stop(true).
			const bool stopping = stop.stop_requested();
			auto job = pool->pop(priorities_);
			lock.unlock();
			if (!job)
			{
				if (stopping)
				{
					break;
				}
				continue;
			}

			if (do_run(job))
			{
				Logger::handle().write(LogTypes::Sequence, std::format("completed work {} [ {} ] on {}", job->title(), priority_string(job->priority()), worker_title()));
			}
		}
		Logger::handle().write(LogTypes::Sequence, std::format("stopped thread for {}", worker_title()));
	}

	auto ThreadWorker::do_run(const std::shared_ptr<Job>& job) -> bool
	{
		try
		{
			auto result = job->work();
			if (!result)
			{
				Logger::handle().write(
					LogTypes::Error, std::format("cannot complete {} [ {} ] on {} : {}", job->title(), priority_string(job->priority()), worker_title(), result.error()));

				return false;
			}

			return true;
		}
		catch (const std::exception& message)
		{
			Logger::handle().write(LogTypes::Exception,
								   std::format("cannot complete {} [ {} ] on {} : {}", job->title(), priority_string(job->priority()), worker_title(), message.what()));

			return false;
		}
		catch (...)
		{
			Logger::handle().write(LogTypes::Exception,
								   std::format("cannot complete {} [ {} ] on {} : unexpected error", job->title(), priority_string(job->priority()), worker_title()));

			return false;
		}
	}
} // namespace Thread
