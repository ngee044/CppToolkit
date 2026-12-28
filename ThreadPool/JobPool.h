#pragma once

#include "JobPriorities.h"

#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Thread
{
	class Job;
	class JobPool : public std::enable_shared_from_this<JobPool>
	{
	public:
		JobPool(const std::string& job_pool_title = "JobPool");
		virtual ~JobPool(void);

		auto get_ptr(void) -> std::shared_ptr<JobPool>;

		auto clear(void) -> void;
		auto clear(JobPriorities priority) -> void;
		auto uncompleted_jobs(const std::string& backup_folder) -> std::vector<std::vector<uint8_t>>;

		auto push(std::shared_ptr<Job> job) -> std::expected<void, std::string>;
		auto pop(const std::vector<JobPriorities>& priorities) -> std::shared_ptr<Job>;

		auto notify_callback(const std::function<void(JobPriorities)>& callback) -> void;

		auto job_pool_title(const std::string& title) -> void;
		auto job_pool_title(void) -> const std::string;

		auto job_count(const std::vector<JobPriorities>& priorities) -> const size_t;

		auto lock(bool condition) -> void;
		auto lock(void) -> const bool;

	private:
		friend class ThreadPool;
		using JobQueues = std::map<JobPriorities, std::deque<std::shared_ptr<Job>>>;
		auto extract_queue(JobPriorities priority) -> JobQueues::node_type;
		static auto discard_queue(JobQueues::node_type discarded) -> void;
		auto discard_queued(bool lock_new_jobs) -> void;

	private:
		std::mutex mutex_;
		std::string job_pool_title_;
		bool lock_condition_;
		std::function<void(JobPriorities)> notify_callback_;
		JobQueues job_queues_;
	};
} // namespace Thread
