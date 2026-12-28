#include "Job.h"

#include "Converter.h"
#include "File.h"
#include "Generator.h"
#include "JobPool.h"
#include "Logger.h"

#include <bit>
#include <cstring>
#include <filesystem>
#include <format>
#include <locale>
#include <optional>
#include <utility>

#include <boost/json.hpp>

using namespace Utilities;

namespace Thread
{
	namespace
	{
		constexpr auto little_endian(int32_t value) -> int32_t
		{
			if constexpr (std::endian::native == std::endian::big)
			{
				return std::byteswap(value);
			}
			return value;
		}
	}

	Job::Job(JobPriorities priority, const std::string& title, bool use_time_stamp) : title_(title), use_time_stamp_(use_time_stamp), priority_(priority) {}

	Job::Job(JobPriorities priority, const std::vector<uint8_t>& data, const std::string& title, bool use_time_stamp)
		: title_(title), use_time_stamp_(use_time_stamp), data_(data), priority_(priority)
	{
	}

	Job::Job(JobPriorities priority, const std::function<std::expected<void, std::string>(void)>& callback, const std::string& title, bool use_time_stamp)
		: title_(title), use_time_stamp_(use_time_stamp), priority_(priority), callback1_(callback)
	{
	}

	Job::Job(JobPriorities priority, bool condition, const std::function<std::expected<void, std::string>(bool)>& callback, const std::string& title, bool use_time_stamp)
		: title_(title), use_time_stamp_(use_time_stamp), data_{ static_cast<uint8_t>(condition) }, priority_(priority), callback2_(callback)
	{
	}

	Job::Job(JobPriorities priority,
			 int32_t condition,
			 const std::function<std::expected<void, std::string>(const int&)>& callback,
			 const std::string& title,
			 bool use_time_stamp)
		: title_(title), use_time_stamp_(use_time_stamp), data_(sizeof(condition)), priority_(priority), callback3_(callback)
	{
		const auto value = little_endian(condition);
		std::memcpy(data_.data(), &value, sizeof(value));
	}

	Job::Job(JobPriorities priority,
			 const std::vector<uint8_t>& data,
			 const std::function<std::expected<void, std::string>(const std::vector<uint8_t>&)>& callback,
			 const std::string& title,
			 bool use_time_stamp)
		: title_(title), use_time_stamp_(use_time_stamp), data_(data), priority_(priority), callback4_(callback)
	{
	}

	auto Job::get_ptr(void) -> std::shared_ptr<Job> { return shared_from_this(); }

	auto Job::job_pool(std::shared_ptr<JobPool> pool) -> void { job_pool_ = pool; }

	auto Job::priority(void) -> const JobPriorities { return priority_; }

	auto Job::title(const std::string& new_title) -> void { title_ = new_title; }

	auto Job::title(void) -> const std::string { return title_; }

	auto Job::data(const std::vector<uint8_t>& data_array) -> void { data_ = data_array; }

	auto Job::work(void) -> std::expected<void, std::string>
	{
		auto start_time_flag = Logger::handle().chrono_start();

		load();
		if (!temporary_file_.empty() && data_.empty())
		{
			return std::unexpected(std::format("cannot read job backup: {}", temporary_file_));
		}

		auto result = callback_safe_caller();
		destroy();

		if (result)
		{
			Logger::handle().write(LogTypes::Debug, std::format("completed work on {} [ {} ]", title_, priority_string(priority_)),
								   use_time_stamp_ ? std::optional{ start_time_flag } : std::nullopt);
		}
		return result;
	}

	auto Job::destroy(void) -> void
	{
		if (temporary_file_.empty())
		{
			return;
		}

		std::error_code ec;
		std::filesystem::remove(temporary_file_, ec);
		if (ec)
		{
			Logger::handle().write(LogTypes::Error, std::format("cannot destroy a file : {} => {}", temporary_file_, ec.message()));
		}

		temporary_file_.clear();
	}

	auto Job::to_json(void) -> const std::string
	{
		boost::json::object message{ { "job_title", title_ } };
#ifdef USE_ENCRYPT_MODULE
		message["job_data"] = Converter::to_base64(data_);
#else
		message["job_data"] = boost::json::value_from(data_);
#endif

		return boost::json::serialize(message);
	}

	auto Job::save(const std::string& folder_name) -> void
	{
		if (data_.empty())
		{
			return;
		}

		std::string priority = "";
		switch (priority_)
		{
		case JobPriorities::Low:
			priority = "low";
			break;
		case JobPriorities::Normal:
			priority = "normal";
			break;
		case JobPriorities::High:
			priority = "high";
			break;
		case JobPriorities::Top:
			priority = "top";
			break;
		default:
			return;
		}

		std::error_code error;
		auto folder = std::filesystem::temp_directory_path(error);
		if (error)
		{
			Logger::handle().write(LogTypes::Error, error.message());
			return;
		}

		const auto path = folder / folder_name / std::format("{}.{}", Generator::guid(), priority);
		File target;
		if (auto opened = target.open(path.string(), std::ios::out | std::ios::binary | std::ios::trunc, std::locale{}); !opened)
		{
			Logger::handle().write(LogTypes::Error, opened.error());
			return;
		}
		const auto written = target.write_bytes(data_);
		target.close();
		if (!written)
		{
			Logger::handle().write(LogTypes::Error, written.error());
			std::filesystem::remove(path, error);
			return;
		}

		temporary_file_ = path.string();
		data_.clear();
	}

	auto Job::load(void) -> void
	{
		if (temporary_file_.empty())
		{
			return;
		}

		File source;
		if (auto opened = source.open(temporary_file_, std::ios::in | std::ios::binary, std::locale{}); !opened)
		{
			data_.clear();
			return;
		}
		auto data = source.read_bytes();
		data_ = std::move(data).value_or(std::vector<uint8_t>{});
	}

	auto Job::get_data(void) -> std::vector<uint8_t>& { return data_; }

	auto Job::get_data(void) const -> const std::vector<uint8_t>& { return data_; }

	auto Job::get_job_pool(void) -> std::shared_ptr<JobPool> { return job_pool_.lock(); }

	auto Job::working(void) -> std::expected<void, std::string>
	{
		return std::unexpected(std::format("cannot complete {}::working because it does not implemented", title_));
	}

	auto Job::callback_safe_caller(void) -> std::expected<void, std::string>
	{
		try
		{
			if (callback1_)
			{
				return callback1_();
			}
			if (callback2_)
			{
				return callback2_(!data_.empty() && data_.front() == 1);
			}
			if (callback3_)
			{
				if (data_.size() < sizeof(int32_t))
				{
					return std::unexpected(std::format("cannot complete {} [ {} ] : missing int payload", title_, priority_string(priority_)));
				}

				int32_t value;
				std::memcpy(&value, data_.data(), sizeof(value));
				return callback3_(little_endian(value));
			}
			if (callback4_)
			{
				return callback4_(data_);
			}
			return working();
		}
		catch (const std::exception& message)
		{
			return std::unexpected(std::format("cannot complete {} [ {} ] on Job : {}", title_, priority_string(priority_), message.what()));
		}
		catch (...)
		{
			return std::unexpected(std::format("cannot complete {} [ {} ] on Job : unexpected error", title_, priority_string(priority_)));
		}
	}
} // namespace Thread
