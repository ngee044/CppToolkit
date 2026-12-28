#include "Log.h"

#include "Converter.h"

#include <boost/json.hpp>

#include <chrono>
#include <array>
#include <string_view>
#include <utility>
#include <format>

namespace Utilities
{
	namespace
	{
		constexpr auto type_name(LogTypes type) -> std::string_view
		{
			constexpr std::array<std::string_view, 9> names{ "", "EXCEPTION", "ERROR", "WARNING", "INFORMATION", "DEBUG", "SEQUENCE", "PARAMETER", "PACKET" };
			const auto index = std::to_underlying(type);
			return index < names.size() ? names[index] : std::string_view{};
		}
	}

	Log::Log(const LogTypes& type, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time)
		: log_type_(type), time_point_(std::chrono::system_clock::now()), end_time_flag_(std::chrono::high_resolution_clock::now()), start_time_flag_(time)
	{
	}

	Log::~Log() = default;

	LogTypes Log::log_type() const { return log_type_; }

	std::string Log::time_stamp() const
	{
		std::chrono::duration<double, std::milli> diff = end_time_flag_ - start_time_flag_.value();
		return std::format("[{} ms]", diff.count());
	}

	std::string Log::create_json(const std::string& message) const
	{
		const auto message_type = type_name(log_type_);
		const auto datetime_str = std::format("{:%F %T}", std::chrono::floor<std::chrono::microseconds>(time_point_));

		boost::json::object json_message;
		json_message["datetime"] = datetime_str;
		json_message["message"] = message;

		if (!message_type.empty())
		{
			json_message["message_type"] = message_type;
		}

		if (start_time_flag() != std::nullopt)
		{
			json_message["time_stamp"] = time_stamp();
		}

		return boost::json::serialize(json_message);
	}

	std::string Log::create_message(const std::string& message) const
	{
		const auto message_type = type_name(log_type_);
		const auto datetime_str = std::format("{:%F %T}", std::chrono::floor<std::chrono::microseconds>(time_point_));

		if (message_type.empty())
		{
			std::string result = std::format("[{}]{}", datetime_str, message);
			return start_time_flag() ? std::format("{} {}", result, time_stamp()) : result;
		}

		std::string result = std::format("[{}][{}] {}", datetime_str, message_type, message);
		return start_time_flag() ? std::format("{} {}", result, time_stamp()) : result;
	}
	std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>> Log::start_time_flag() const { return start_time_flag_; }

	StringLog::StringLog(const LogTypes& type, const std::string& message, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time)
		: Log(type, time), log_message_(message)
	{
	}

	StringLog::~StringLog() = default;

	std::string StringLog::to_json() const { return create_json(log_message_); }
	std::string StringLog::to_string() const { return std::format("{}\n", create_message(log_message_)); }

	WStringLog::WStringLog(const LogTypes& type, const std::wstring& message, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time)
		: Log(type, time), log_message_(message)
	{
	}

	WStringLog::~WStringLog() = default;

	std::string WStringLog::to_json() const { return create_json(Converter::to_string(log_message_)); }
	std::string WStringLog::to_string() const { return std::format("{}\n", create_message(Converter::to_string(log_message_))); }

	U16StringLog::U16StringLog(const LogTypes& type,
							   const std::u16string& message,
							   const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time)
		: Log(type, time), log_message_(message)
	{
	}

	U16StringLog::~U16StringLog() = default;

	std::string U16StringLog::to_json() const { return create_json(Converter::to_string(log_message_)); }
	std::string U16StringLog::to_string() const { return std::format("{}\n", create_message(Converter::to_string(log_message_))); }

	U32StringLog::U32StringLog(const LogTypes& type,
							   const std::u32string& message,
							   const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time)
		: Log(type, time), log_message_(message)
	{
	}

	U32StringLog::~U32StringLog() = default;

	std::string U32StringLog::to_json() const { return create_json(Converter::to_string(log_message_)); }
	std::string U32StringLog::to_string() const { return std::format("{}\n", create_message(Converter::to_string(log_message_))); }

} // namespace Utilities
