#include "AWSSQSConsumer.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <format>
#include <random>
#include <utility>

using namespace Thread;

namespace AWSService
{
	AWSSQSConsumer::AWSSQSConsumer(const Aws::Client::ClientConfiguration& config, const AWSSQSConsumerConfig& consume_config)
		: AWSSQSBase(config), consume_config_(consume_config)
	{
	}

	AWSSQSConsumer::AWSSQSConsumer(const std::string& access_key_id,
								   const std::string& secret_key,
								   const std::string& target_region,
								   const AWSSQSConsumerConfig& consume_config)
		: AWSSQSBase(access_key_id, secret_key, target_region), consume_config_(consume_config)
	{
	}

	AWSSQSConsumer::AWSSQSConsumer(const std::string& access_key_id,
								   const std::string& secret_key,
								   const Aws::Client::ClientConfiguration& config,
								   const AWSSQSConsumerConfig& consume_config)
		: AWSSQSBase(access_key_id, secret_key, config), consume_config_(consume_config)
	{
	}

	AWSSQSConsumer::~AWSSQSConsumer() { stop(); }

	auto AWSSQSConsumer::register_consume_handler(std::function<std::expected<void, std::string>(const std::string&)> handler) -> std::expected<void, std::string>
	{
		std::scoped_lock lock(state_mutex_);
		if (poll_stop_.stop_possible())
		{
			return std::unexpected("cannot change handler while consuming");
		}
		handler_.swap(handler);

		return {};
	}

	auto AWSSQSConsumer::start_consume() -> std::expected<void, std::string>
	{
		std::scoped_lock lock(state_mutex_);
		if (thread_pool_ == nullptr || stopping_)
		{
			return std::unexpected("thread pool is not available");
		}

		if (handler_ == nullptr)
		{
			return std::unexpected("handler is not initialized");
		}

		if (poll_stop_.stop_possible())
		{
			return std::unexpected("consumer already running");
		}
		if (consume_config_.wait_time_seconds < 0 || consume_config_.wait_time_seconds > 20)
		{
			return std::unexpected("wait_time_seconds must be between 0 and 20");
		}

		try
		{
			std::stop_source source;
			// Receipt handles must be returned to the queue this run received them from.
			auto job = std::make_shared<Job>(
				JobPriorities::LongTerm, [this, url = Aws::String(sqs_url_.c_str()), stop = source.get_token()] { return poll_messages(url, stop); }, "poll_messages");
			poll_stop_ = std::move(source);
			auto queued = thread_pool_->push(std::move(job));
			if (!queued)
			{
				poll_stop_ = std::stop_source{ std::nostopstate };
			}
			return queued;
		}
		catch (const std::exception& error)
		{
			// Notification can throw after the worker has already acquired the job.
			poll_stop_.request_stop();
			return std::unexpected(std::format("failed to start SQS polling: {}", error.what()));
		}
		catch (...)
		{
			poll_stop_.request_stop();
			return std::unexpected("failed to start SQS polling");
		}
	}

	auto AWSSQSConsumer::poll_messages(const Aws::String& queue_url, std::stop_token stop) -> std::expected<void, std::string>
	{
		const auto max_msgs = std::clamp(consume_config_.max_number_of_messages, 1, 10);
		int empty_count = 0;
		int error_count = 0;
		std::mt19937 rng{ std::random_device{}() };

		auto jitter = [&](int ms) -> int
		{
			int amp = static_cast<int>(ms * 0.10);
			if (amp <= 0)
			{
				return std::max(ms, 0);
			}
			std::uniform_int_distribution<int> dist(-amp, amp);
			int with_jitter = ms + dist(rng);
			return std::max(0, with_jitter);
		};

		auto on_empty = [&]() -> int
		{
			empty_count = std::min(empty_count + 1, 1000);
			int delay = std::min(500 + empty_count * 500, 5000);
			return jitter(delay);
		};

		auto on_error = [&]() -> int
		{
			error_count = std::min(error_count + 1, 10);
			long long factor = 1LL << error_count;
			long long exp_ms = factor * 500LL;
			int delay = static_cast<int>(std::min(exp_ms, 30000LL));
			return jitter(delay);
		};

		std::mutex mutex;
		std::condition_variable_any backoff;
		while (!stop.stop_requested())
		{
			const auto polled_at = std::chrono::steady_clock::now();
			auto result = receive_process_once(queue_url, consume_config_.wait_time_seconds, consume_config_.visibility_timeout, max_msgs);
			if (stop.stop_requested())
			{
				break;
			}
			if (result)
			{
				error_count = 0;
				// An empty long poll has already waited for a message.
				if (!*result || std::chrono::steady_clock::now() - polled_at >= std::chrono::seconds(1))
				{
					empty_count = 0;
					continue;
				}
			}

			const auto delay = std::chrono::milliseconds(result ? on_empty() : on_error());
			std::unique_lock wait_lock(mutex);
			backoff.wait_for(wait_lock, stop, delay, [] { return false; });
		}

		auto released = release_unfinished_messages(queue_url);
		if (!released)
		{
			consume_result_ = released;
		}
		return released;
	}

	auto AWSSQSConsumer::stop_consume() -> std::expected<void, std::string> { return basic_stop_message(); }

	auto AWSSQSConsumer::is_running() const -> bool
	{
		std::scoped_lock lock(state_mutex_);
		return poll_stop_.stop_possible() && !poll_stop_.stop_requested();
	}
} // namespace AWSService
