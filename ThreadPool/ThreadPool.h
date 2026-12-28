#pragma once

#include "JobPriorities.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Thread
{
	class Job;
	class JobPool;
	class ThreadWorker;
	class ThreadPool : public std::enable_shared_from_this<ThreadPool>
	{
	public:
		ThreadPool(const std::string& title = "ThreadPool");
		virtual ~ThreadPool(void);

		auto get_ptr(void) -> std::shared_ptr<ThreadPool>;

		auto uncompleted_jobs(const std::string& backup_folder) -> std::vector<std::vector<uint8_t>>;
		auto push(std::shared_ptr<Job> job) -> std::expected<void, std::string>;
		auto push(std::shared_ptr<ThreadWorker> worker) -> void;
		auto add_worker(std::shared_ptr<ThreadWorker> worker) -> std::expected<void, std::string>;
		auto remove_workers(JobPriorities priority) -> std::expected<size_t, std::string>;

		auto lock(bool lock_condition) -> void;
		auto lock(void) -> bool;

		auto thread_title(const std::string& title) -> void;
		auto thread_title(void) -> const std::string;

		auto start(void) -> std::expected<void, std::string>;
		auto pause(bool pause) -> void;
		auto stop(bool stop_immediately = false) -> std::expected<void, std::string>;

		auto job_pool(void) -> std::shared_ptr<JobPool>;

	protected:
		auto notify_callback(JobPriorities priority) -> void;

	private:
		bool pause_ = false;
		bool working_ = false;
		std::mutex mutex_;
		std::mutex lifecycle_mutex_;
		std::string thread_title_;
		std::shared_ptr<JobPool> job_pool_;
		std::vector<std::shared_ptr<ThreadWorker>> thread_workers_;
	};
} // namespace Thread
