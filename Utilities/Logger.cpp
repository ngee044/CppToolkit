#include "Logger.h"

#include "File.h"
#include "Converter.h"

#include <tuple>
#include <chrono>
#include <charconv>
#include <iostream>
#include <filesystem>
#include <string_view>
#include <stdexcept>
#include <fstream>
#include <format>
#include <utility>

namespace Utilities
{
	namespace
	{
		auto valid_log_date(std::string_view date) -> bool
		{
			if (date.size() != 10 || date[4] != '-' || date[7] != '-')
			{
				return false;
			}
			const auto parse = [](std::string_view text, unsigned& value)
			{
				const auto end = text.data() + text.size();
				const auto [next, error] = std::from_chars(text.data(), end, value);
				return error == std::errc{} && next == end;
			};

			unsigned year{}, month{}, day{};
			if (!parse(date.substr(0, 4), year) || !parse(date.substr(5, 2), month) || !parse(date.substr(8), day))
			{
				return false;
			}
			return (std::chrono::year(static_cast<int>(year)) / month / day).ok();
		}
	}

	Logger::Logger(void)
		: database_mode_(false)
		, file_backup_mode_(false)
		, write_interval_(0)
		, max_lines_(10000)
		, file_mode_(LogTypes::Information)
		, console_mode_(LogTypes::Error)
		, log_name_("log")
		, max_file_size_(2097152)
		, life_cycle_period_(7)
	{
		try
		{
			locale_mode(std::locale(""));
		}
		catch (const std::runtime_error&)
		{
			locale_mode(std::locale::classic());
		}
		log_root_ = std::format("{}/", std::filesystem::current_path().string());
	}

	Logger::~Logger(void) { stop(); }

	void Logger::life_cycle(uint16_t cycle) { life_cycle_period_ = cycle; }

	uint16_t Logger::life_cycle(void) const { return life_cycle_period_; }

	void Logger::max_file_size(size_t size) { max_file_size_.store(size); }

	size_t Logger::max_file_size(void) const { return max_file_size_.load(); }

	void Logger::max_lines(size_t line_count) { max_lines_ = line_count; }

	size_t Logger::max_lines(void) const { return max_lines_; }

	void Logger::locale_mode(const std::locale& mode)
	{
		locale_ = mode;

		std::wcout.imbue(locale_);
	}

	std::locale Logger::locale_mode(void) const { return locale_; }

	void Logger::log_root(const std::string& root)
	{
		log_root_ = root;

		if (log_root_.empty())
		{
			log_root_ = std::format("{}/", std::filesystem::current_path().string());
		}
	}

	std::string Logger::log_root(void) const { return log_root_; }

	void Logger::file_mode(const LogTypes& mode) { file_mode_ = mode; }

	LogTypes Logger::file_mode(void) const { return file_mode_.load(); }

	void Logger::console_mode(const LogTypes& mode) { console_mode_ = mode; }

	LogTypes Logger::console_mode(void) const { return console_mode_.load(); }

	void Logger::database_mode(bool mode) { database_mode_ = mode; }

	bool Logger::database_mode(void) const { return database_mode_.load(); }

	auto Logger::write_interval(uint16_t milli_seconds) -> void
	{
		std::scoped_lock lock(mutex_);
		write_interval_ = milli_seconds;
		condition_.notify_one();
	}

	uint16_t Logger::write_interval(void) const { return write_interval_.load(); }

	void Logger::set_notification_for_database(const std::function<bool(const std::string&, const std::vector<std::string>&)>& notification)
	{
		auto replacement = notification ? std::make_shared<DatabaseNotification>(notification) : nullptr;
		std::scoped_lock lock(mutex_);
		notification_.swap(replacement);
	}

	void Logger::start(const std::string& name)
	{
		stop();

		std::scoped_lock lock(mutex_);
		if (joining_ || thread_.joinable())
		{
			return;
		}

		log_name_ = name;
		thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
	}

	std::chrono::time_point<std::chrono::high_resolution_clock> Logger::chrono_start(void) const { return std::chrono::high_resolution_clock::now(); }

	template <typename Entry, typename String>
	auto Logger::enqueue(LogTypes type, const String& message, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time) -> void
	{
		std::scoped_lock lock(mutex_);
		if (joining_ || !thread_.joinable() || thread_.get_stop_token().stop_requested()
			|| (type > file_mode_.load() && type > console_mode_.load() && !(database_mode_.load() && notification_)))
		{
			return;
		}

		messages_.push_back(std::make_shared<Entry>(type, message, time));
		if (write_interval_ == 0)
		{
			condition_.notify_one();
		}
	}

	auto Logger::write(const LogTypes& type, const std::string& message, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time) -> void
	{
		enqueue<StringLog>(type, message, time);
	}

	auto Logger::write(const LogTypes& type, const std::wstring& message, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time) -> void
	{
		enqueue<WStringLog>(type, message, time);
	}

	auto Logger::write(const LogTypes& type, const std::u16string& message, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time)
		-> void
	{
		enqueue<U16StringLog>(type, message, time);
	}

	auto Logger::write(const LogTypes& type, const std::u32string& message, const std::optional<std::chrono::time_point<std::chrono::high_resolution_clock>>& time)
		-> void
	{
		enqueue<U32StringLog>(type, message, time);
	}

	auto Logger::stop(void) -> void
	{
		std::unique_lock lock(mutex_);
		const auto caller = std::this_thread::get_id();
		if (joining_)
		{
			// The database callback can request stop while another caller is joining it.
			if (*joining_ != caller)
			{
				condition_.wait(lock, [this] { return !joining_; });
			}
			return;
		}
		if (!thread_.joinable())
		{
			return;
		}

		thread_.request_stop();
		if (thread_.get_id() == caller)
		{
			return;
		}

		joining_ = thread_.get_id();
		lock.unlock();
		thread_.join();
		lock.lock();
		joining_.reset();
		condition_.notify_all();
	}

	auto Logger::run(std::stop_token stop) -> void
	{
		check_life_cycle();
		write_log({ std::make_shared<StringLog>(LogTypes::None, "[START]") });
		while (true)
		{
			std::unique_lock lock(mutex_);
			const auto interval = write_interval_.load();
			const auto ready = [this, interval] { return !messages_.empty() || write_interval_.load() != interval; };
			if (interval == 0)
			{
				condition_.wait(lock, stop, ready);
			}
			else
			{
				condition_.wait_for(lock, stop, std::chrono::milliseconds(interval), ready);
			}

			const bool stopping = stop.stop_requested();
			std::vector<std::shared_ptr<Log>> messages;
			messages.swap(messages_);
			lock.unlock();

			if (!messages.empty())
			{
				write_log(messages);
			}
			if (stopping)
			{
				break;
			}
		}
		write_log({ std::make_shared<StringLog>(LogTypes::None, "[STOP]") });
		check_life_cycle();
	}

	auto Logger::write_log(const std::vector<std::shared_ptr<Log>>& messages) -> void
	{
		const auto now = std::chrono::system_clock::now();
		const auto file_name = (std::filesystem::path(log_root_) / std::format("{}_{:%Y-%m-%d}", log_name_, now)).string();

		decltype(notification_) notify;
		if (database_mode_.load())
		{
			std::scoped_lock lock(mutex_);
			notify = notification_;
		}
		const auto [console_messages, file_messages, database_messages] = convert_log(messages, notify != nullptr);

		write_console(console_messages);
		if (notify && !database_messages.empty())
		{
			try
			{
				(*notify)(log_name_, database_messages);
			}
			catch (...)
			{
				// Reporting through this logger would invoke the failing callback again.
				std::cerr << "Logger database notification failed.\n";
			}
		}
		auto removed_lines = write_file(std::format("{}.log", file_name), file_messages);

		if (!file_backup_mode_)
		{
			return;
		}

		if (max_lines_ > 0)
		{
			backup_file(removed_lines, std::format("{}.backup", file_name));
			return;
		}

		backup_file(std::format("{}.log", file_name), std::format("{}.backup", file_name));
	}

	std::tuple<std::vector<std::string>, std::vector<std::string>, std::vector<std::string>> Logger::convert_log(const std::vector<std::shared_ptr<Log>>& messages,
																												 bool include_database)
	{
		std::string temp_string;
		std::vector<std::string> database_messages;
		std::vector<std::string> console_messages;
		std::vector<std::string> file_messages;
		const LogTypes console_mode = console_mode_.load();
		const LogTypes file_mode = file_mode_.load();
		for (auto& message : messages)
		{
			temp_string = message->to_string();

			if (include_database)
			{
				database_messages.push_back(message->to_json());
			}

			if (message->log_type() <= console_mode)
			{
				console_messages.push_back(temp_string);
			}

			if (message->log_type() <= file_mode)
			{
				file_messages.push_back(temp_string);
			}
		}

		return { std::move(console_messages), std::move(file_messages), std::move(database_messages) };
	}

	void Logger::write_console(const std::vector<std::string>& messages)
	{
		if (console_mode_ == LogTypes::None)
		{
			return;
		}

		if (messages.empty())
		{
			return;
		}

		for (const auto& msg : messages)
		{
			std::cout << msg;
		}

		// stdout is fully buffered when it is a pipe, so without this the log stays invisible
		// to `docker logs` until the buffer fills or the process exits
		std::cout.flush();
	}

	std::deque<std::string> Logger::write_file(const std::string& target_path, const std::vector<std::string>& messages)
	{
		std::deque<std::string> removed_lines;

		if (file_mode_ == LogTypes::None)
		{
			return removed_lines;
		}

		if (messages.empty())
		{
			return removed_lines;
		}

		const auto line_limit = max_lines_.load();
		if (line_limit == 0)
		{
			File file;
			auto open_result = file.open(target_path, std::ios::out | std::ios::app, locale_);
			if (open_result)
			{
				file.write_lines(messages);
				file.close();
			}

			return removed_lines;
		}

		std::error_code error;
		const auto status = std::filesystem::symlink_status(target_path, error);
		std::deque<std::string> read_lines;
		if (status.type() != std::filesystem::file_type::not_found)
		{
			File file;
			if (!std::filesystem::is_regular_file(status) || !file.open(target_path, std::ios::in, locale_))
			{
				return removed_lines;
			}
			auto file_lines = file.read_lines();
			if (!file_lines)
			{
				return removed_lines;
			}
			read_lines = std::move(*file_lines);
		}

		for (const auto& message : messages)
		{
			while (read_lines.size() >= line_limit)
			{
				if (file_backup_mode_)
				{
					removed_lines.push_back(std::move(read_lines.front()));
				}
				read_lines.pop_front();
			}
			read_lines.push_back(message);
		}

		if (!File::replace(target_path, [&read_lines](File& output) { return output.write_lines(read_lines); }, std::ios::out, locale_))
		{
			return {};
		}

		return removed_lines;
	}

	void Logger::backup_file(const std::string& source_path, const std::string& backup_path)
	{
		if (file_mode_ == LogTypes::None)
		{
			return;
		}

		if (!std::filesystem::exists(source_path))
		{
			return;
		}

		if (std::filesystem::file_size(source_path) < max_file_size_.load())
		{
			return;
		}

		File source;
		source.open(source_path, std::ios::in | std::ios::binary, locale_);
		auto source_data = source.read_bytes();
		if (!source_data)
		{
			return;
		}
		source.close();

		File backup;
		backup.open(backup_path, std::ios::out | std::ios::binary | std::ios::app, locale_);
		backup.write_bytes(source_data.value());
		backup.close();

		std::filesystem::resize_file(source_path, 0);
	}

	void Logger::backup_file(const std::deque<std::string>& source_data, const std::string& backup_path)
	{
		if (file_mode_ == LogTypes::None)
		{
			return;
		}

		if (source_data.empty())
		{
			return;
		}

		File backup;
		backup.open(backup_path, std::ios::out | std::ios::app, locale_);
		backup.write_lines(source_data, true);
		backup.close();
	}

	auto Logger::check_life_cycle(void) -> void
	{
		if (file_mode_ == LogTypes::None || log_name_.empty())
		{
			return;
		}

		const auto prefix = log_name_ + "_";
		const auto now = std::filesystem::file_time_type::clock::now();
		std::error_code error;
		std::filesystem::directory_iterator iterator(log_root_, error), end;
		for (; !error && iterator != end; iterator.increment(error))
		{
			const auto& path = iterator->path();
			const auto stem = path.stem().string();
			if (path.extension() != ".log" || !stem.starts_with(prefix) || !valid_log_date(std::string_view(stem).substr(prefix.size())))
			{
				continue;
			}

			std::error_code file_error;
			if (!iterator->is_regular_file(file_error) || iterator->is_symlink(file_error) || file_error)
			{
				continue;
			}

			const auto modified = iterator->last_write_time(file_error);
			if (!file_error && std::chrono::duration_cast<std::chrono::days>(now - modified).count() > life_cycle_period_.load())
			{
				std::filesystem::remove(path, file_error);
			}
		}
	}

#pragma region Handle
	std::unique_ptr<Logger> Logger::handle_;
	std::once_flag Logger::once_;

	Logger& Logger::handle(void)
	{
		std::call_once(once_, []() { handle_.reset(new Logger); });

		return *handle_.get();
	}

	void Logger::destroy(void) { handle_.reset(); }
#pragma endregion
}
