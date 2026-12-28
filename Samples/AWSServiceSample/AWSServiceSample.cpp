#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <format>
#include <expected>
#include <algorithm>
#include <cctype>

#include "Logger.h"
#include "LogTypes.h"
#include "Generator.h"
#include "ArgumentParser.h"
#include "SampleOptions.h"

#include "AWSS3Client.h"
#include "AWSSQSPublisher.h"
#include "AWSSQSConsumer.h"

#include <aws/core/Aws.h>
#include <aws/core/client/ClientConfiguration.h>
#include <aws/core/http/Scheme.h>

using namespace Utilities;
using namespace AWSService;

#ifdef _DEBUG
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Sequence;
#else
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Information;
#endif

std::string access_key_;
std::string secret_key_;
std::string region_ = "us-east-1";
std::string endpoint_;		// e.g. http://localhost:4566 (LocalStack); empty = real AWS
std::string mode_ = "both"; // s3 | sqs | both

std::string bucket_ = "cpptoolkit-sample-bucket";
std::string object_key_ = "sample.txt";

std::string queue_url_;
std::string message_ = "Hello from CppToolkit AWSService sample";
std::string retry_message_;
std::string message_group_id_; // required for FIFO (*.fifo) queues, leave empty for standard
std::string message_deduplication_id_;
int consume_seconds_ = 5;
bool fail_handler_ = false;

auto parse_arguments(ArgumentParser& arguments) -> void;
auto print_help_message() -> void;
auto make_client_config() -> Aws::Client::ClientConfiguration;
auto run_s3_demo(void) -> bool;
auto run_sqs_demo(void) -> bool;

auto main(int32_t argc, char* argv[]) -> int32_t
{
	ArgumentParser arguments(argc, argv);
	if (arguments.to_string("--help") != std::nullopt)
	{
		print_help_message();
		return 0;
	}

	if (!Samples::parse_log_levels(arguments, write_console_, write_file_) || !Samples::parse_count(arguments, "--consume_seconds", consume_seconds_))
	{
		return 1;
	}
	parse_arguments(arguments);

	if (auto value = arguments.to_string("--fail_handler"))
	{
		std::ranges::transform(*value, value->begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
		if (*value != "true" && *value != "false")
		{
			std::cerr << "Error: --fail_handler must be true or false.\n";
			return 1;
		}
		fail_handler_ = *value == "true";
	}

	if (mode_ != "s3" && mode_ != "sqs" && mode_ != "both")
	{
		std::cout << "Error: --mode must be one of: s3, sqs, both" << std::endl;
		print_help_message();
		return 1;
	}
	const auto blank = [](const std::string& value) { return value.find_first_not_of(" \t\r\n\f\v") == std::string::npos; };
	if (arguments.to_string("--endpoint") && blank(endpoint_))
	{
		std::cerr << "Error: --endpoint requires a URL.\n";
		return 1;
	}
	if ((arguments.to_string("--access_key") || arguments.to_string("--secret_key")) && (blank(access_key_) || blank(secret_key_)))
	{
		std::cerr << "Error: --access_key and --secret_key must be provided together.\n";
		return 1;
	}
	if (arguments.to_string("--retry_message") && (blank(retry_message_) || retry_message_ == message_))
	{
		std::cerr << "Error: --retry_message requires a distinct previous message body.\n";
		return 1;
	}
	if (blank(region_) || (mode_ != "sqs" && (blank(bucket_) || blank(object_key_))))
	{
		std::cerr << "Error: region, S3 bucket and object key must not be empty.\n";
		return 1;
	}

	Logger::handle().file_mode(write_file_);
	Logger::handle().console_mode(write_console_);
	Logger::handle().log_root(arguments.program_folder());
	Logger::handle().start("AWSServiceSample");

	// The AWS SDK for C++ must be initialised once before any client is used and
	// shut down once after every client is destroyed. The AWSService library does
	// NOT do this for you, so the application owns the lifecycle.
	Aws::SDKOptions options;
	Aws::InitAPI(options);
	bool success = true;

	if (mode_ == "s3" || mode_ == "both")
	{
		success = run_s3_demo();
	}

	if (mode_ == "sqs" || mode_ == "both")
	{
		success = run_sqs_demo() && success;
	}

	Aws::ShutdownAPI(options);

	Logger::handle().write(LogTypes::Information, "AWSServiceSample completed.");
	Logger::handle().stop();
	Logger::destroy();

	return success ? 0 : 1;
}

auto make_client_config() -> Aws::Client::ClientConfiguration
{
	Aws::Client::ClientConfiguration config;
	config.region = region_.c_str();

	if (!endpoint_.empty())
	{
		config.endpointOverride = endpoint_.c_str();
		if (endpoint_.starts_with("http://"))
		{
			config.scheme = Aws::Http::Scheme::HTTP;
		}
	}

	return config;
}

static auto transfer_s3_object(const std::filesystem::path& directory) -> bool
{
	auto config = make_client_config();

	// With explicit keys use the credential-based constructor; otherwise fall back
	// to the default credential provider chain (env vars, ~/.aws, IAM role, ...).
	// For a custom endpoint (LocalStack) path-style addressing is required.
	std::unique_ptr<AWSS3Client> s3;
	if (!access_key_.empty())
	{
		s3 = std::make_unique<AWSS3Client>(Aws::String(access_key_.c_str()), Aws::String(secret_key_.c_str()), config);
	}
	else
	{
		s3 = std::make_unique<AWSS3Client>(config, /*use_virtual_addressing=*/endpoint_.empty());
	}

	const Aws::String bucket(bucket_.c_str());
	const Aws::String key(object_key_.c_str());

	auto exists = s3->bucket_exists(bucket);
	if (!exists)
	{
		Logger::handle().write(LogTypes::Error, std::format("bucket_exists failed: {}", exists.error()));
		return false;
	}
	if (!exists.value())
	{
		auto created = s3->create_bucket(bucket);
		if (!created)
		{
			Logger::handle().write(LogTypes::Error, std::format("create_bucket failed: {}", created.error()));
			return false;
		}
		Logger::handle().write(LogTypes::Information, std::format("bucket created: {}", bucket_));
	}
	else
	{
		Logger::handle().write(LogTypes::Information, std::format("bucket already exists: {}", bucket_));
		auto present = s3->file_exists(bucket, key);
		if (!present)
		{
			Logger::handle().write(LogTypes::Error, std::format("file_exists failed: {}", present.error()));
			return false;
		}
		if (*present)
		{
			Logger::handle().write(LogTypes::Error, "S3 sample will not overwrite an existing object.");
			return false;
		}
	}

	const auto upload_path = (directory / "upload.txt").string();
	{
		std::ofstream out(upload_path, std::ios::out | std::ios::binary | std::ios::trunc);
		out << "CppToolkit AWSService S3 sample payload\n";
		out.close();
		if (!out)
		{
			Logger::handle().write(LogTypes::Error, "cannot write S3 sample payload");
			return false;
		}
	}

	auto uploaded = s3->upload_file(bucket, key, Aws::String(upload_path.c_str()));
	if (!uploaded)
	{
		Logger::handle().write(LogTypes::Error, std::format("upload_file failed: {}", uploaded.error()));
		return false;
	}
	Logger::handle().write(LogTypes::Information, std::format("uploaded: {} -> s3://{}/{}", upload_path, bucket_, object_key_));

	auto files = s3->list_files(bucket);
	if (!files)
	{
		Logger::handle().write(LogTypes::Error, std::format("list_files failed: {}", files.error()));
	}
	else
	{
		for (const auto& name : files.value())
		{
			Logger::handle().write(LogTypes::Information, std::format("object: {}", name));
		}
	}

	const auto download_path = (directory / "download.txt").string();
	auto downloaded = s3->download_file(bucket, key, Aws::String(download_path.c_str()));
	if (!downloaded)
	{
		Logger::handle().write(LogTypes::Error, std::format("download_file failed: {}", downloaded.error()));
	}
	else
	{
		Logger::handle().write(LogTypes::Information, std::format("downloaded to: {}", download_path));
	}

	auto url = s3->generate_presigned_url(bucket, key, 3600);
	if (!url)
	{
		Logger::handle().write(LogTypes::Error, std::format("generate_presigned_url failed: {}", url.error()));
	}
	else
	{
		Logger::handle().write(LogTypes::Information, "presigned GET url (1h): generated");
	}

	auto deleted = s3->delete_file(bucket, key);
	if (!deleted)
	{
		Logger::handle().write(LogTypes::Error, std::format("delete_file failed: {}", deleted.error()));
	}
	else
	{
		Logger::handle().write(LogTypes::Information, std::format("deleted object: {}", object_key_));
	}
	return files && downloaded && url && deleted;
}

auto run_s3_demo(void) -> bool
{
	Logger::handle().write(LogTypes::Information, "=== S3 demo ===");
	std::error_code error;
	const auto directory = std::filesystem::temp_directory_path(error) / ("cpptoolkit_s3_" + Generator::guid());
	if (error || !std::filesystem::create_directory(directory, error))
	{
		Logger::handle().write(LogTypes::Error, "cannot create temporary S3 sample directory");
		return false;
	}

	const auto success = transfer_s3_object(directory);
	std::filesystem::remove_all(directory, error);
	if (error)
	{
		Logger::handle().write(LogTypes::Error, std::format("cannot remove temporary S3 sample directory: {}", error.message()));
		return false;
	}
	return success;
}

auto run_sqs_demo(void) -> bool
{
	Logger::handle().write(LogTypes::Information, "=== SQS demo ===");

	if (queue_url_.empty())
	{
		Logger::handle().write(LogTypes::Error, "SQS demo skipped: --queue_url is required.");
		return mode_ == "both";
	}

	auto config = make_client_config();

	// Publisher: send_message is synchronous and does not require start().
	std::unique_ptr<AWSSQSPublisher> publisher;
	if (!access_key_.empty())
	{
		publisher = std::make_unique<AWSSQSPublisher>(access_key_, secret_key_, config);
	}
	else
	{
		publisher = std::make_unique<AWSSQSPublisher>(config);
	}
	// Send to an explicitly named queue. (The sqs_url()-based send_message overload
	// is the alternative when the publisher targets a single preconfigured queue.)
	auto sent = publisher->send_message_to(Aws::String(queue_url_.c_str()), Aws::String(message_.c_str()), Aws::String(message_group_id_.c_str()),
										   Aws::String(message_deduplication_id_.c_str()));
	if (!sent)
	{
		Logger::handle().write(LogTypes::Error, std::format("send_message failed: {}", sent.error()));
		return false;
	}
	else
	{
		Logger::handle().write(LogTypes::Information, std::format("message sent: {}", message_));
	}

	// Consumer: polls in a background ThreadPool job, invoking the handler per message.
	AWSSQSConsumerConfig consume_config;
	consume_config.wait_time_seconds = 2; // short long-poll so the run window stays responsive
	consume_config.visibility_timeout = 30;
	consume_config.max_number_of_messages = 1;

	bool received = false;
	bool retried = false;
	std::unique_ptr<AWSSQSConsumer> consumer;
	if (!access_key_.empty())
	{
		consumer = std::make_unique<AWSSQSConsumer>(access_key_, secret_key_, config, consume_config);
	}
	else
	{
		consumer = std::make_unique<AWSSQSConsumer>(config, consume_config);
	}
	consumer->sqs_url(queue_url_);

	// Returning {} deletes the message; std::unexpected keeps it for redelivery.
	// A message left unfinished when the consumer stops becomes visible to other consumers at once.
	auto handler_registered = consumer->register_consume_handler(
		[&received, &retried](const std::string& body) -> std::expected<void, std::string>
		{
			if (body == message_)
			{
				received = true;
			}
			else if (!retry_message_.empty() && body == retry_message_)
			{
				retried = true;
			}
			else
			{
				return std::unexpected("unrelated message left for redelivery");
			}
			Logger::handle().write(LogTypes::Information, std::format("[consumer] received: {}", body));
			if (fail_handler_)
			{
				return std::unexpected("failed by --fail_handler");
			}
			return {};
		});
	if (!handler_registered)
	{
		Logger::handle().write(LogTypes::Error, std::format("register_consume_handler failed: {}", handler_registered.error()));
		return false;
	}

	auto started = consumer->start();
	if (!started)
	{
		Logger::handle().write(LogTypes::Error, std::format("consumer start failed: {}", started.error()));
		return false;
	}

	auto consuming = consumer->start_consume();
	if (!consuming)
	{
		Logger::handle().write(LogTypes::Error, std::format("start_consume failed: {}", consuming.error()));
		consumer->stop();
		return false;
	}

	Logger::handle().write(LogTypes::Information, std::format("consuming for {} seconds...", consume_seconds_));
	std::this_thread::sleep_for(std::chrono::seconds(consume_seconds_));

	auto stopped = consumer->stop_consume();
	if (!stopped)
	{
		Logger::handle().write(LogTypes::Error, std::format("stop_consume failed: {}", stopped.error()));
	}
	consumer->stop();

	if (!received || (!retry_message_.empty() && !retried))
	{
		Logger::handle().write(LogTypes::Error, "SQS sample message was not received.");
		return false;
	}
	Logger::handle().write(LogTypes::Information, "SQS demo finished.");
	return stopped.has_value();
}

auto parse_arguments(ArgumentParser& arguments) -> void
{
	auto string_target = arguments.to_string("--access_key");
	if (string_target != std::nullopt)
	{
		access_key_ = string_target.value();
	}

	string_target = arguments.to_string("--secret_key");
	if (string_target != std::nullopt)
	{
		secret_key_ = string_target.value();
	}

	string_target = arguments.to_string("--region");
	if (string_target != std::nullopt)
	{
		region_ = string_target.value();
	}

	string_target = arguments.to_string("--endpoint");
	if (string_target != std::nullopt)
	{
		endpoint_ = string_target.value();
	}

	string_target = arguments.to_string("--mode");
	if (string_target != std::nullopt)
	{
		mode_ = string_target.value();
	}

	string_target = arguments.to_string("--bucket");
	if (string_target != std::nullopt)
	{
		bucket_ = string_target.value();
	}

	string_target = arguments.to_string("--object_key");
	if (string_target != std::nullopt)
	{
		object_key_ = string_target.value();
	}

	string_target = arguments.to_string("--queue_url");
	if (string_target != std::nullopt)
	{
		queue_url_ = string_target.value();
	}

	string_target = arguments.to_string("--message");
	if (string_target != std::nullopt)
	{
		message_ = string_target.value();
	}

	string_target = arguments.to_string("--message_group_id");
	if (string_target != std::nullopt)
	{
		message_group_id_ = string_target.value();
	}
	retry_message_ = arguments.to_string("--retry_message").value_or("");

	string_target = arguments.to_string("--message_deduplication_id");
	if (string_target != std::nullopt)
	{
		message_deduplication_id_ = string_target.value();
	}
}

auto print_help_message() -> void
{
	std::cout << "Usage: AWSServiceSample [OPTIONS]" << std::endl;
	std::cout << "Options:" << std::endl;
	std::cout << "  --help                        Show this help message and exit" << std::endl;
	std::cout << "  --mode <s3|sqs|both>          Which demo to run (default: both)" << std::endl;
	std::cout << "  --access_key <key>            AWS access key id (omit to use the default credential chain)" << std::endl;
	std::cout << "  --secret_key <key>            AWS secret access key" << std::endl;
	std::cout << "  --region <region>             AWS region (default: us-east-1)" << std::endl;
	std::cout << "  --endpoint <url>              Custom endpoint, e.g. http://localhost:4566 for LocalStack" << std::endl;
	std::cout << "  --bucket <name>               S3 bucket name (default: cpptoolkit-sample-bucket)" << std::endl;
	std::cout << "  --object_key <key>            S3 object key (default: sample.txt)" << std::endl;
	std::cout << "  --queue_url <url>             SQS queue URL (required for sqs mode)" << std::endl;
	std::cout << "  --message <text>              SQS message body" << std::endl;
	std::cout << "  --retry_message <text>        Also consume this previously failed message body" << std::endl;
	std::cout << "  --message_group_id <id>       SQS message group id (required for FIFO queues)" << std::endl;
	std::cout << "  --message_deduplication_id <id> SQS dedup id (FIFO without content-based dedup)" << std::endl;
	std::cout << "  --consume_seconds <n>         Seconds to consume before stopping (default: 5)" << std::endl;
	std::cout << "  --fail_handler <bool>         Fail every received message instead of deleting it (default: false)" << std::endl;
	std::cout << "  --write_console_log <level>   Console log level (default: 6 Debug/Sequence, 4 Information)" << std::endl;
	std::cout << "  --write_file_log <level>      File log level (default: 0 None)" << std::endl;
	std::cout << std::endl;
	std::cout << "Examples:" << std::endl;
	std::cout << "  # LocalStack (S3 + SQS)" << std::endl;
	std::cout << "  AWSServiceSample --endpoint http://localhost:4566 --access_key test --secret_key test \\" << std::endl;
	std::cout << "                   --bucket demo --queue_url http://localhost:4566/000000000000/demo-queue" << std::endl;
	std::cout << std::endl;
	std::cout << "  # Real AWS, S3 only, default credential chain" << std::endl;
	std::cout << "  AWSServiceSample --mode s3 --region ap-northeast-2 --bucket my-bucket" << std::endl;
}
