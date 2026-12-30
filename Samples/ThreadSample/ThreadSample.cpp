// ThreadSample.cpp : This file contains the 'main' function. Program execution
// begins and ends there.
//

#include <iostream>

#include "ArgumentParser.h"
#include "SampleOptions.h"
#include "Converter.h"
#include "Job.h"
#include "Logger.h"
#include "ThreadPool.h"
#include "ThreadWorker.h"

#include <expected>
#include <format>

#include <string>
#include <vector>
#include <optional>

using namespace Utilities;
using namespace Thread;

uint32_t max_count_ = 10;
uint16_t write_interval_ = 1000;
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Information;

auto main(int32_t argc, char* argv[]) -> int32_t
{
	ArgumentParser arguments(argc, argv);
	if (!Samples::parse_log_levels(arguments, write_console_, write_file_) || !Samples::parse_count(arguments, "--max_count", max_count_))
	{
		return 1;
	}

	Logger::handle().file_mode(write_file_);
	Logger::handle().console_mode(write_console_);
	Logger::handle().write_interval(write_interval_);
	Logger::handle().log_root(arguments.program_folder());

	Logger::handle().start("ThreadSample");

	int32_t exit_code = 0;
	for (uint32_t i = 0; i < max_count_; ++i)
	{
		std::unique_ptr<ThreadPool> pool = std::make_unique<ThreadPool>();
		pool->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::High }));
		pool->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::Normal }));
		auto start_result = pool->start();
		if (!start_result)
		{
			exit_code = 1;
			Logger::handle().write(LogTypes::Error, std::format("Failed to start a thread pool: {}", start_result.error()));
			pool.reset();

			continue;
		}

		auto removed = pool->remove_workers(JobPriorities::Normal);
		if (!removed)
		{
			exit_code = 1;
			Logger::handle().write(LogTypes::Error, std::format("Failed to remove a worker: {}", removed.error()));
		}

		auto push_result = pool->push(std::make_shared<Job>(JobPriorities::High,
															[i]() -> std::expected<void, std::string>
															{
																Logger::handle().write(LogTypes::Information, std::format("High: {}", i));
																return {};
															}));
		if (!push_result)
		{
			exit_code = 1;
			Logger::handle().write(LogTypes::Error, std::format("Failed to push a job: {}", push_result.error()));
		}

		auto stop_result = pool->stop();
		if (!stop_result)
		{
			exit_code = 1;
			Logger::handle().write(LogTypes::Error, std::format("Failed to stop a thread pool: {}", stop_result.error()));
		}

		pool.reset();
	}

	Logger::handle().stop();
	Logger::destroy();

	return exit_code;
}
