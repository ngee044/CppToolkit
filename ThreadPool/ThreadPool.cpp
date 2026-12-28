#include "ThreadPool.h"

#include "JobPool.h"
#include "Logger.h"
#include "ThreadWorker.h"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

using namespace Utilities;

namespace Thread
{
	ThreadPool::ThreadPool(const std::string& title) : thread_title_(title), job_pool_(std::make_shared<JobPool>(std::format("JobPool on {}", title))) {}

	ThreadPool::~ThreadPool(void)
	{
		stop(true);

		if (job_pool_ != nullptr)
		{
			job_pool_->notify_callback(nullptr);
		}

		for (const auto& worker : thread_workers_)
		{
			worker->detach();
		}
		thread_workers_.clear();
		job_pool_.reset();

		Logger::handle().write(LogTypes::Debug, std::format("destroyed {}", thread_title_));
	}

	auto ThreadPool::get_ptr(void) -> std::shared_ptr<ThreadPool> { return shared_from_this(); }

	auto ThreadPool::uncompleted_jobs(const std::string& backup_folder) -> std::vector<std::vector<uint8_t>>
	{
		if (job_pool_ == nullptr)
		{
			Logger::handle().write(LogTypes::Warning, "cannot get uncompleted jobs by null job_pool");

			return {};
		}

		return job_pool_->uncompleted_jobs(backup_folder);
	}

	auto ThreadPool::push(std::shared_ptr<Job> job) -> std::expected<void, std::string>
	{
		if (job_pool_ == nullptr)
		{
			return std::unexpected("cannot push a job into null JobPool");
		}

		return job_pool_->push(job);
	}

	auto ThreadPool::push(std::shared_ptr<ThreadWorker> worker) -> void
	{
		if (auto result = add_worker(std::move(worker)); !result)
		{
			Logger::handle().write(LogTypes::Warning, result.error());
		}
	}

	auto ThreadPool::add_worker(std::shared_ptr<ThreadWorker> worker) -> std::expected<void, std::string>
	{
		if (worker == nullptr)
		{
			return std::unexpected("cannot push a null ThreadWorker");
		}

		std::scoped_lock lock(mutex_);
		if (std::ranges::contains(thread_workers_, worker))
		{
			return {};
		}

		auto title = std::format("{} ThreadWorker on {}", priority_string(worker->priorities()), thread_title_);
		thread_workers_.push_back(worker);
		if (!worker->attach(job_pool_, pause_, std::move(title)))
		{
			thread_workers_.pop_back();
			return std::unexpected("cannot add an active worker or a worker still attached to a pool");
		}
		if (working_)
		{
			if (auto result = worker->launch(false); !result)
			{
				thread_workers_.pop_back();
				worker->detach();
				return std::unexpected(std::format("cannot add worker to {}: {}", thread_title_, result.error()));
			}
		}
		return {};
	}

	auto ThreadPool::remove_workers(JobPriorities priority) -> std::expected<size_t, std::string>
	{
		// Serialize lifecycle operations (start/stop/remove_workers) so two of them cannot
		// call worker->stop()/start() on the same worker concurrently outside mutex_.
		std::scoped_lock<std::mutex> lifecycle_lock(lifecycle_mutex_);

		if (job_pool_ == nullptr)
		{
			return std::unexpected("cannot remove workers due to null JobPool");
		}

		std::vector<std::shared_ptr<ThreadWorker>> workers_to_stop;
		JobPool::JobQueues::node_type discarded;
		{
			std::scoped_lock<std::mutex> lock(mutex_);

			// No allocations during compaction, which moves shared_ptrs between slots.
			workers_to_stop.reserve(thread_workers_.size());
			std::erase_if(thread_workers_,
						  [priority, &workers_to_stop](const auto& worker)
						  {
							  if (!worker->remove_priority(priority))
							  {
								  return false;
							  }
							  workers_to_stop.push_back(worker);
							  return true;
						  });
			// A replacement worker can accept jobs as soon as mutex_ is released.
			discarded = job_pool_->extract_queue(priority);
		}

		JobPool::discard_queue(std::move(discarded));
		if (workers_to_stop.empty())
		{
			return std::unexpected("no worker to remove");
		}

		for (auto& worker : workers_to_stop)
		{
			worker->stop();
			worker->detach();
		}

		return workers_to_stop.size();
	}

	auto ThreadPool::lock(bool lock_condition) -> void
	{
		if (job_pool_ == nullptr)
		{
			Logger::handle().write(LogTypes::Warning, "cannot lock null JobPool");

			return;
		}

		job_pool_->lock(lock_condition);
	}

	auto ThreadPool::lock(void) -> bool
	{
		if (job_pool_ == nullptr)
		{
			Logger::handle().write(LogTypes::Warning, "cannot check null JobPool");

			return false;
		}

		return job_pool_->lock();
	}

	auto ThreadPool::thread_title(const std::string& title) -> void
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		thread_title_ = title;

		if (job_pool_ != nullptr)
		{
			job_pool_->job_pool_title(title);
		}

		for (auto& worker : thread_workers_)
		{
			worker->worker_title(title);
		}
	}

	auto ThreadPool::thread_title(void) -> const std::string
	{
		std::scoped_lock lock(mutex_);
		return thread_title_;
	}

	auto ThreadPool::start(void) -> std::expected<void, std::string>
	{
		std::scoped_lock lifecycle_lock(lifecycle_mutex_);
		std::scoped_lock lock(mutex_);
		if (working_)
		{
			return std::unexpected("already started");
		}

		std::weak_ptr<ThreadPool> weak_self = weak_from_this();
		if (!weak_self.expired())
		{
			job_pool_->notify_callback(
				[weak_self](JobPriorities priority)
				{
					if (auto self = weak_self.lock())
					{
						self->notify_callback(priority);
					}
				});
		}
		else
		{
			job_pool_->notify_callback([this](JobPriorities priority) { notify_callback(priority); });
		}

		// A failed launch must leave queued jobs untouched, including long-running jobs.
		for (size_t i = 0; i < thread_workers_.size(); ++i)
		{
			if (auto result = thread_workers_[i]->launch(true); !result)
			{
				while (i > 0)
				{
					thread_workers_[--i]->stop();
				}
				return std::unexpected(std::string(result.error()));
			}
		}

		working_ = true;
		for (const auto& worker : thread_workers_)
		{
			worker->activate();
		}
		return {};
	}

	auto ThreadPool::pause(bool pause) -> void
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		pause_ = pause;

		for (auto& worker : thread_workers_)
		{
			worker->pause(pause_);
		}
	}

	auto ThreadPool::stop(bool stop_immediately) -> std::expected<void, std::string>
	{
		std::scoped_lock lifecycle_lock(lifecycle_mutex_);
		std::vector<std::shared_ptr<ThreadWorker>> workers;
		{
			std::scoped_lock lock(mutex_);
			if (!working_)
			{
				return std::unexpected("not started");
			}

			workers = thread_workers_;
			working_ = false;
		}
		if (stop_immediately)
		{
			job_pool_->discard_queued(true);
		}
		else
		{
			job_pool_->lock(true);
		}

		// A running job may depend on work queued for another paused worker.
		for (const auto& worker : workers)
		{
			worker->request_stop();
		}

		std::optional<std::string> stop_error;
		for (auto& worker : workers)
		{
			auto result = worker->stop();
			if (!result && !stop_error.has_value())
			{
				stop_error = result.error();
			}
		}

		job_pool_->lock(false);

		if (stop_error.has_value())
		{
			return std::unexpected(stop_error.value());
		}

		return {};
	}

	auto ThreadPool::job_pool(void) -> std::shared_ptr<JobPool> { return job_pool_; }

	auto ThreadPool::notify_callback(JobPriorities priority) -> void
	{
		Logger::handle().write(LogTypes::Sequence, std::format("notify one for {} priority", priority_string(priority)));

		std::vector<std::shared_ptr<ThreadWorker>> workers;
		{
			std::scoped_lock<std::mutex> lock(mutex_);

			workers = thread_workers_;
		}

		for (auto& worker : workers)
		{
			worker->notify_one(priority);
		}
	}
} // namespace Thread
