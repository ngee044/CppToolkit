#include "AWSSQSBase.h"
#include "ThreadWorker.h"

#include <format>
#include <utility>

using namespace Thread;

namespace AWSService
{

	AWSSQSBase::AWSSQSBase(const Aws::Client::ClientConfiguration& config) : sqs_client_(config), client_config_(config) {}

	AWSSQSBase::AWSSQSBase(const std::string& access_key_id, const std::string& secret_key, const std::string& target_region)
		: credentials_(access_key_id, secret_key), client_config_()
	{
		client_config_.region = target_region;
		sqs_client_ = Aws::SQS::SQSClient(credentials_, nullptr, client_config_);
	}

	AWSSQSBase::AWSSQSBase(const std::string& access_key_id, const std::string& secret_key, const Aws::Client::ClientConfiguration& config)
		: credentials_(access_key_id, secret_key), client_config_(config)
	{
		sqs_client_ = Aws::SQS::SQSClient(credentials_, nullptr, client_config_);
	}

	AWSSQSBase::~AWSSQSBase() { stop(); }

	auto AWSSQSBase::sqs_url() -> std::string
	{
		std::scoped_lock lock(state_mutex_);
		return sqs_url_;
	}

	auto AWSSQSBase::sqs_url(const std::string& sqs_url) -> void
	{
		std::scoped_lock lock(state_mutex_);
		sqs_url_ = sqs_url;
	}

	auto AWSSQSBase::start() -> std::expected<void, std::string>
	{
		std::scoped_lock lifecycle_lock(lifecycle_mutex_);
		if (auto stopped = destroy_thread_pool(); !stopped)
		{
			return stopped;
		}

		std::promise<void> completion;
		auto future = completion.get_future().share();
		std::scoped_lock lock(state_mutex_);
		auto created = create_thread_pool();
		if (!created)
		{
			return std::unexpected(created.error());
		}

		auto pool = std::move(thread_pool_);
		auto started = pool->start();
		if (!started)
		{
			return started;
		}

		thread_pool_ = std::move(pool);
		stop_promise_ = std::move(completion);
		stop_future_ = std::move(future);
		return {};
	}

	auto AWSSQSBase::stop() -> void { basic_stop_message(); }

	auto AWSSQSBase::wait_stop() -> std::expected<void, std::string>
	{
		std::unique_lock lock(state_mutex_);
		auto stopped = stop_future_;
		lock.unlock();
		if (stopped.valid())
		{
			stopped.wait();
		}
		return {};
	}

	auto AWSSQSBase::basic_send_message(const Aws::String& queue_url,
										const Aws::String& message_body,
										Aws::String message_group_id,
										Aws::String message_deduplication_id,
										int delay_seconds) -> std::expected<void, std::string>
	{
		Aws::SQS::Model::SendMessageRequest request;
		request.SetQueueUrl(queue_url);
		request.SetMessageBody(message_body);

		if (delay_seconds > 0)
		{
			request.SetDelaySeconds(delay_seconds);
		}

		if (!message_group_id.empty())
		{
			request.SetMessageGroupId(message_group_id);
		}

		if (!message_deduplication_id.empty())
		{
			request.SetMessageDeduplicationId(message_deduplication_id);
		}

		auto outcome = sqs_client_.SendMessage(request);
		if (!outcome.IsSuccess())
		{
			return std::unexpected(std::format("Failed to send message: {}", outcome.GetError().GetMessage().c_str()));
		}

		return {};
	}

	auto AWSSQSBase::receive_process_once(const Aws::String& queue_url, int wait_time_seconds, int visibility_timeout, int max_number_of_messages)
		-> std::expected<bool, std::string>
	{
		if (handler_ == nullptr)
		{
			return std::unexpected("handler is not registered");
		}

		Aws::SQS::Model::ReceiveMessageRequest request;
		request.SetQueueUrl(queue_url);
		request.SetWaitTimeSeconds(wait_time_seconds);
		request.SetVisibilityTimeout(visibility_timeout);
		request.SetMaxNumberOfMessages(max_number_of_messages);

		std::erase_if(unfinished_receipts_, [now = std::chrono::steady_clock::now()](const auto& receipt) { return receipt.second <= now; });
		auto outcome = sqs_client_.ReceiveMessage(request);
		if (!outcome.IsSuccess())
		{
			return std::unexpected(std::format("Failed to receive message: {}", outcome.GetError().GetMessage().c_str()));
		}

		const auto& messages = outcome.GetResult().GetMessages();
		if (messages.empty())
		{
			return true;
		}

		const auto visible_at = std::chrono::steady_clock::now() + std::chrono::seconds(visibility_timeout);
		for (const auto& message : messages)
		{
			unfinished_receipts_.emplace_back(message.GetReceiptHandle(), visible_at);
		}

		for (const auto& message : messages)
		{
			// Keep the rest of the batch visible to the next consumer after shutdown.
			if (poll_stop_.stop_requested())
			{
				break;
			}
			const auto& body = message.GetBody();
			std::string message_body(body.data(), body.size());

			std::expected<void, std::string> handled;
			try
			{
				handled = handler_(message_body);
			}
			catch (const std::exception& e)
			{
				return std::unexpected(std::format("handler exception: {}", e.what()));
			}
			catch (...)
			{
				return std::unexpected("unknown handler exception");
			}

			if (!handled)
			{
				return std::unexpected(handled.error());
			}

			Aws::SQS::Model::DeleteMessageRequest delete_request;
			delete_request.SetQueueUrl(queue_url);
			delete_request.SetReceiptHandle(message.GetReceiptHandle());

			auto delete_response = sqs_client_.DeleteMessage(delete_request);
			if (!delete_response.IsSuccess())
			{
				consume_result_ = std::unexpected("failed to delete one or more SQS messages");
				return std::unexpected(std::string(delete_response.GetError().GetMessage().c_str()));
			}
			std::erase_if(unfinished_receipts_, [&message](const auto& receipt) { return receipt.first == message.GetReceiptHandle(); });
		}

		return false;
	}

	auto AWSSQSBase::release_unfinished_messages(const Aws::String& queue_url) -> std::expected<void, std::string>
	{
		std::expected<void, std::string> released;
		const auto receipts = std::exchange(unfinished_receipts_, {});
		for (const auto& [receipt_handle, visible_at] : receipts)
		{
			// Once the timeout has passed, another consumer may already be processing the message.
			if (std::chrono::steady_clock::now() >= visible_at)
			{
				continue;
			}

			Aws::SQS::Model::ChangeMessageVisibilityRequest request;
			request.SetQueueUrl(queue_url);
			request.SetReceiptHandle(receipt_handle);
			request.SetVisibilityTimeout(0);

			auto outcome = sqs_client_.ChangeMessageVisibility(request);
			if (!outcome.IsSuccess())
			{
				released = std::unexpected(std::format("Failed to release message: {}", outcome.GetError().GetMessage().c_str()));
				// Without an answer from SQS, trying the rest would only delay the stop.
				if (outcome.GetError().GetResponseCode() == Aws::Http::HttpResponseCode::REQUEST_NOT_MADE)
				{
					break;
				}
			}
		}

		return released;
	}

	auto AWSSQSBase::basic_receive_message(const Aws::String& queue_url, int wait_time_seconds, int visibility_timeout, int max_number_of_messages)
		-> std::expected<void, std::string>
	{
		if (handler_ == nullptr)
		{
			return std::unexpected("handler is not registered");
		}

		return thread_pool_->push(std::make_shared<Job>(
			JobPriorities::LongTerm,
			[this, queue_url, wait_time_seconds, visibility_timeout, max_number_of_messages]() -> std::expected<void, std::string>
			{
				auto result = receive_process_once(queue_url, wait_time_seconds, visibility_timeout, max_number_of_messages);
				if (!result)
				{
					return std::unexpected(result.error());
				}
				return {};
			},
			"ReceiveMessageJob"));
	}

	auto AWSSQSBase::basic_stop_message() -> std::expected<void, std::string>
	{
		std::scoped_lock lifecycle_lock(lifecycle_mutex_);
		return destroy_thread_pool();
	}

	auto AWSSQSBase::create_thread_pool() -> std::expected<void, std::string>
	{
		try
		{
			auto pool = std::make_unique<ThreadPool>();
			pool->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::LongTerm }));
			thread_pool_ = std::move(pool);
		}
		catch (const std::exception& e)
		{
			return std::unexpected(std::format("[SQSConsumer]Failed to create thread pool: {}", e.what()));
		}

		return {};
	}

	auto AWSSQSBase::destroy_thread_pool() -> std::expected<void, std::string>
	{
		std::unique_lock lock(state_mutex_);
		if (thread_pool_ == nullptr)
		{
			return {};
		}

		// Prevent new jobs while the loop exits. Its handler can still query consumer state.
		stopping_ = true;
		poll_stop_.request_stop();
		lock.unlock();

		auto stopped = thread_pool_->stop();
		if (!stopped)
		{
			return stopped;
		}

		lock.lock();
		thread_pool_.reset();
		poll_stop_ = std::stop_source{ std::nostopstate };
		stopping_ = false;
		stop_promise_.set_value();
		return std::exchange(consume_result_, {});
	}
} // namespace AWSService
