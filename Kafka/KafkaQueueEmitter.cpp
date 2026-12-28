#include "KafkaQueueEmitter.h"

#include "Logger.h"

#include <chrono>
#include <format>
#include <future>
#include <memory>

using namespace Utilities;

namespace Kafka
{
	namespace
	{
		using Producer = kafka::clients::producer::KafkaProducer;
		constexpr auto delivery_timeout = std::chrono::seconds(10);
	} // namespace

	KafkaQueueEmitter::KafkaQueueEmitter(const KafkaConfig& config) : KafkaBase(config)
	{
		Logger::handle().write(LogTypes::Information, "KafkaQueueEmitter initialized");
	}

	KafkaQueueEmitter::~KafkaQueueEmitter(void) { disconnect(); }

	auto KafkaQueueEmitter::send(const KafkaMessage& message) -> DeliveryResult
	{
		auto results = send_records({ &message, 1 });
		return std::move(results.front());
	}

	auto KafkaQueueEmitter::send_batch(const std::vector<KafkaMessage>& messages) -> std::vector<DeliveryResult> { return send_records(messages); }

	auto KafkaQueueEmitter::send_records(std::span<const KafkaMessage> messages) -> std::vector<DeliveryResult>
	{
		if (messages.empty())
		{
			return {};
		}
		if (!is_connected() || producer_ == nullptr)
		{
			return std::vector<DeliveryResult>(messages.size(), DeliveryResult(DeliveryResult::Status::Failed, "Failed to send message", "Producer is not connected"));
		}

		const auto deadline = std::chrono::steady_clock::now() + delivery_timeout;
		std::vector<std::future<DeliveryResult>> deliveries;
		deliveries.reserve(messages.size());
		bool enqueued = false;
		for (const auto& message : messages)
		{
			auto promise = std::make_shared<std::promise<DeliveryResult>>();
			deliveries.push_back(promise->get_future());
			try
			{
				producer_->send(
					create_producer_record(message),
					[promise](const kafka::clients::producer::RecordMetadata& metadata, const kafka::Error& error)
					{
						if (error)
						{
							promise->set_value(DeliveryResult(DeliveryResult::Status::Failed, "Message delivery failed", error.message()));
							return;
						}
						promise->set_value(DeliveryResult(DeliveryResult::Status::Success, std::format("Message delivered: {}", metadata.toString())));
					},
					Producer::SendOption::ToCopyRecordValue, Producer::ActionWhileQueueIsFull::NoBlock);
				enqueued = true;
			}
			catch (const kafka::KafkaException& e)
			{
				promise->set_value(DeliveryResult(DeliveryResult::Status::Failed, "KafkaException on send", e.what()));
			}
		}

		// flush also drives callbacks when manual event polling is enabled.
		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
		if (enqueued && remaining.count() > 0)
		{
			producer_->flush(remaining);
		}

		std::vector<DeliveryResult> results;
		results.reserve(deliveries.size());
		for (auto& delivery : deliveries)
		{
			if (delivery.wait_until(deadline) == std::future_status::ready)
			{
				results.push_back(delivery.get());
			}
			else
			{
				results.emplace_back(DeliveryResult::Status::Failed, "Message delivery timed out", "No delivery confirmation within 10 seconds; delivery status unknown");
			}
		}
		return results;
	}

	auto KafkaQueueEmitter::flush(void) -> void
	{
		if (producer_ == nullptr)
		{
			Logger::handle().write(LogTypes::Error, "Producer is not connected");
			return;
		}
		if (auto error = producer_->flush(delivery_timeout))
		{
			Logger::handle().write(LogTypes::Error, std::format("Kafka flush failed: {}", error.message()));
		}
	}

	auto KafkaQueueEmitter::close(void) -> void { disconnect(); }

	auto KafkaQueueEmitter::connect(void) -> std::expected<void, std::string>
	{
		if (producer_ != nullptr)
		{
			return {};
		}

		try
		{
			auto properties = config_.get_properties();
			// Every send owns a completion promise, including successful deliveries.
			properties.put("delivery.report.only.error", "false");
			if (!properties.contains("message.timeout.ms") && !properties.contains("delivery.timeout.ms") && !properties.contains("transactional.id"))
			{
				properties.put("message.timeout.ms", std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(delivery_timeout).count()));
			}

			producer_ = std::make_unique<Producer>(properties);
			status_ = KafkaStatus::Connected;
			Logger::handle().write(LogTypes::Information, "Kafka Producer initialized");
			return {};
		}
		catch (const std::exception& e)
		{
			status_ = KafkaStatus::Error;
			auto error = std::format("Producer Connect Error = {}", e.what());
			Logger::handle().write(LogTypes::Error, error);
			return std::unexpected(error);
		}
	}

	auto KafkaQueueEmitter::disconnect(void) -> std::expected<void, std::string>
	{
		if (producer_ == nullptr)
		{
			return {};
		}

		status_ = KafkaStatus::Disconnecting;
		try
		{
			// close performs its own bounded flush, then purges outstanding records.
			producer_->close(delivery_timeout);
			producer_.reset();
			status_ = KafkaStatus::Disconnected;
			Logger::handle().write(LogTypes::Information, "Kafka Producer Disconnected");
			return {};
		}
		catch (const kafka::KafkaException& e)
		{
			status_ = KafkaStatus::Error;
			auto error = std::format("Error Disconnecting producer: {}", e.what());
			Logger::handle().write(LogTypes::Error, error);
			return std::unexpected(error);
		}
	}

	auto KafkaQueueEmitter::create_producer_record(const KafkaMessage& message) -> kafka::clients::producer::ProducerRecord
	{
		kafka::clients::producer::ProducerRecord record(message.topic(), message.partition(),
														message.key().empty() ? kafka::NullKey : kafka::Key(message.key().data(), message.key().size()),
														kafka::Value(message.value().data(), message.value().size()));

		for (const auto& [key, value] : message.get_headers())
		{
			record.headers().emplace_back(key, kafka::Header::Value(value.data(), value.size()));
		}
		return record;
	}
} // namespace Kafka
