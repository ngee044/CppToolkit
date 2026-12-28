#pragma once

#include "KafkaBase.h"
#include "DeliveryResult.hpp"

#include <expected>
#include <span>
#include <string>
#include <vector>

namespace Kafka
{
	class KafkaQueueEmitter : public KafkaBase
	{
	public:
		KafkaQueueEmitter(const KafkaConfig& config);
		~KafkaQueueEmitter(void) override;

		auto send(const KafkaMessage& message) -> DeliveryResult;
		auto send_batch(const std::vector<KafkaMessage>& messages) -> std::vector<DeliveryResult>;

		auto flush(void) -> void;
		auto close(void) -> void;

	protected:
		auto connect(void) -> std::expected<void, std::string> override;
		auto disconnect(void) -> std::expected<void, std::string> override;

		auto create_producer_record(const KafkaMessage& message) -> kafka::clients::producer::ProducerRecord;

	private:
		auto send_records(std::span<const KafkaMessage> messages) -> std::vector<DeliveryResult>;
	};
} // namespace Kafka
