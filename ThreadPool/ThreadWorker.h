#pragma once

#include "JobPriorities.h"

#include <condition_variable>
#include <expected>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace Thread
{
	class Job;
	class JobPool;
	class ThreadWorker : public std::enable_shared_from_this<ThreadWorker>
	{
	public:
		ThreadWorker(const std::vector<JobPriorities>& priorities, const std::string& worker_title = "ThreadWorker");
		virtual ~ThreadWorker(void);

		auto get_ptr(void) -> std::shared_ptr<ThreadWorker>;

		auto start(void) -> std::expected<void, std::string>;
		auto pause(bool pause) -> void;
		auto notify_one(JobPriorities target) -> void;
		auto stop(void) -> std::expected<void, std::string>;

		auto job_pool(std::shared_ptr<JobPool> pool) -> void;

		auto worker_title(const std::string& title) -> void;
		auto worker_title(void) -> std::string;

		auto priorities(void) -> std::vector<JobPriorities>;
		auto priorities(const std::vector<JobPriorities>& priorities) -> void;

	private:
		friend class ThreadPool;
		auto attach(const std::shared_ptr<JobPool>& pool, bool pause, std::string title) -> bool;
		auto detach(void) -> void;
		auto launch(bool deferred) -> std::expected<void, std::string_view>;
		auto activate(void) -> void;
		auto request_stop(void) -> void;
		auto remove_priority(JobPriorities priority) -> bool;
		auto run(std::stop_token stop) -> void;
		auto do_run(const std::shared_ptr<Job>& job) -> bool;

	private:
		std::mutex mutex_;

		bool pause_ = false;
		bool stopping_ = false;
		bool detaching_ = false;
		bool deferred_ = false;
		std::weak_ptr<JobPool> job_pool_;
		std::string thread_worker_title_;
		std::condition_variable_any condition_;
		std::vector<JobPriorities> priorities_;
		// Join before destroying any state used by run().
		std::jthread thread_;
	};
} // namespace Thread
