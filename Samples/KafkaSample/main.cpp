#include <iostream>
#include <format>
#include <string_view>
#include <chrono>
#include <expected>
#include "Generator.h"
#include "KafkaQueueEmitter.h"
#include "KafkaQueueConsume.h"
#include "KafkaConfig.h"
#include "KafkaMessage.h"

using namespace Kafka;

namespace
{
	auto display(std::string_view value) -> std::string
	{
		std::string text;
		for (unsigned char byte : value)
		{
			if (byte < 0x20 || byte == 0x7f)
			{
				text += std::format("\\x{:02x}", byte);
			}
			else
			{
				text += static_cast<char>(byte);
			}
		}
		return text;
	}
}

auto main(void) -> int
{
	Kafka::KafkaConfig producer_config("127.0.0.1:9092");
	producer_config.set_topic("test_topic");
	producer_config.add_config("acks", "all");
	producer_config.add_config("message.timeout.ms", "3000");

	Kafka::KafkaQueueEmitter producer(producer_config);

	{
		auto start_result = producer.start();
		if (!start_result)
		{
			std::cerr << "Producer start failed: " << start_result.error() << std::endl;
			return -1;
		}
	}

	Kafka::KafkaMessage message(producer_config.get_topic(), "myKey", "Hello Kafka from sample code!");
	message.add_header("sample-id", Utilities::Generator::guid());
	{
		const auto delivery_result = producer.send(message);
		if (delivery_result.get_status() != DeliveryResult::Status::Success)
		{
			std::cerr << "Send failed: " << delivery_result.get_message() << std::endl;
			if (delivery_result.get_error().has_value())
			{
				std::cerr << "Error: " << delivery_result.get_error().value() << std::endl;
			}
			producer.stop();
			return -1;
		}
		std::cout << delivery_result.get_message() << std::endl;
	}

	Kafka::KafkaConfig consumer_config("127.0.0.1:9092");
	consumer_config.set_topic(producer_config.get_topic());
	consumer_config.set_group_id("test_consumer_group");
	consumer_config.add_config("auto.offset.reset", "earliest");

	Kafka::KafkaQueueConsume consumer(consumer_config);

	{
		auto start_result = consumer.start();
		if (!start_result)
		{
			std::cerr << "Consumer start failed: " << start_result.error() << std::endl;
			return -1;
		}

		auto sub_result = consumer.subscribe(consumer_config.get_topic());
		if (!sub_result)
		{
			std::cerr << "Consumer subscribe failed: " << sub_result.error() << std::endl;
			return -1;
		}
	}

	{
		std::cout << "Polling messages..." << std::endl;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		bool received = false;
		while (!received && std::chrono::steady_clock::now() < deadline)
		{
			for (const auto& msg : consumer.poll(std::chrono::milliseconds(250)))
			{
				if (msg.topic() != message.topic() || msg.key() != message.key() || msg.value() != message.value() || msg.get_headers() != message.get_headers())
				{
					continue;
				}
				received = true;
				std::cout << "[Consumer] Received: "
						  << "topic=" << msg.topic() << ", key=" << display(msg.key()) << ", value=" << display(msg.value()) << ", partition=" << msg.partition()
						  << ", timestamp=" << msg.timestamp() << std::endl;

				for (const auto& [h_key, h_val] : msg.get_headers())
				{
					std::cout << "   header: " << display(h_key) << " = " << display(h_val) << std::endl;
				}
				break;
			}
		}
		if (!received)
		{
			std::cerr << "Sample message not received before poll timeout" << std::endl;
			return -1;
		}
	}

	producer.flush();
	producer.stop();
	consumer.stop();

	std::cout << "Sample main completed." << std::endl;
	return 0;
}
