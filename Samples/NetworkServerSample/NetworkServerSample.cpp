// NetworkServerSample.cpp : This file contains the 'main' function. Program
// execution begins and ends there.
//

#include <iostream>

#include "ArgumentParser.h"
#include "SampleOptions.h"
#include "Converter.h"
#include "Logger.h"
#include "NetworkServer.h"

#include <expected>
#include <filesystem>
#include <format>

#include <algorithm>
#include <memory>
#include <csignal>
#include <boost/asio/signal_set.hpp>
#include <string>
#include <optional>

using namespace Network;
using namespace Utilities;

auto parse_arguments(const ArgumentParser& arguments) -> bool;

std::shared_ptr<NetworkServer> server_ = nullptr;

#ifdef _DEBUG
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Packet;
#else
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Information;
#endif
uint16_t server_port_ = 9090;
size_t buffer_size_ = 1024;
uint16_t high_priority_count_ = 3;
uint16_t normal_priority_count_ = 3;
uint16_t low_priority_count_ = 3;
uint16_t write_interval_ = 1000;
// Heartbeat configuration (can be overridden by CLI)
bool heartbeat_enable_ = true;
uint32_t heartbeat_interval_sec_cli_ = 5;
uint32_t heartbeat_missed_tolerance_cli_ = 3;
// Maintenance (session cleaner) interval (seconds)
uint32_t maintenance_interval_sec_cli_ = 5;

auto main(int32_t argc, char* argv[]) -> int32_t
{
	ArgumentParser arguments(argc, argv);
	if (!parse_arguments(arguments))
	{
		return 1;
	}

	Logger::handle().file_mode(write_file_);
	Logger::handle().console_mode(write_console_);
	Logger::handle().write_interval(write_interval_);
	Logger::handle().log_root(arguments.program_folder());

	Logger::handle().start("NetworkServerSample");

	boost::asio::io_context control;
	boost::asio::signal_set signals(control, SIGINT, SIGTERM);

	server_ = std::make_shared<NetworkServer>("SampleServer", high_priority_count_, normal_priority_count_, low_priority_count_);
	server_->register_key("test_key");

	server_->received_connection_callback(
		[](const std::string& id, const std::string& sub_id, bool condition) -> std::expected<void, std::string>
		{
			if (server_ == nullptr)
			{
				return std::unexpected("server has no handle");
			}

			Logger::handle().write(LogTypes::Information, std::format("received condition message from "
																	  "NetworkClientSample : [{}:{}] => {}",
																	  id, sub_id, condition));

			return {};
		});
	server_->received_message_callback(
		[](const std::string& id, const std::string& sub_id, const std::string& message) -> std::expected<void, std::string>
		{
			if (server_ == nullptr)
			{
				return std::unexpected("server has no handle");
			}

			Logger::handle().write(LogTypes::Information, std::format("received_message: {}", message));

			return server_->send_binary(Converter::to_array("send_binary"), message, id, sub_id);
		});
	server_->received_binary_callback(
		[](const std::string& id, const std::string& sub_id, const std::string& message, const std::vector<uint8_t>& data) -> std::expected<void, std::string>
		{
			if (server_ == nullptr)
			{
				return std::unexpected("server has no handle");
			}

			Logger::handle().write(LogTypes::Information, std::format("received_binary: {}", message));

			return server_->send_message(message, id, sub_id);
		});
	server_->received_file_callback(
		[](const std::string& id, const std::string& sub_id, const std::string& message, const std::vector<uint8_t>& file_path) -> std::expected<void, std::string>
		{
			std::error_code error;
			std::filesystem::remove(Converter::to_string(file_path), error);
			if (error)
			{
				Logger::handle().write(LogTypes::Warning, std::format("cannot remove received file: {}", error.message()));
			}
			if (server_ == nullptr)
			{
				return std::unexpected("server has no handle");
			}

			Logger::handle().write(LogTypes::Information, std::format("received_file: {}", message));

			return server_->send_message(message, id, sub_id);
		});
	server_->received_files_callback(
		[](const std::string& id, const std::string& sub_id, const std::vector<std::string>& failures,
		   const std::vector<std::pair<std::string, std::string>>& successes) -> std::expected<void, std::string>
		{
			if (server_ == nullptr)
			{
				return std::unexpected("server has no handle");
			}

			Logger::handle().write(LogTypes::Information, std::format("received_files: successes[{}], failures[{}]", successes.size(), failures.size()));

			return {};
		});

#ifdef USE_ENCRYPT_MODULE
	server_->encrypt_mode(true);
#endif

	// Enable/disable heartbeat via CLI (default: enabled, 5s)
	server_->heartbeat_mode(heartbeat_enable_, heartbeat_interval_sec_cli_);
	server_->heartbeat_tolerance(heartbeat_missed_tolerance_cli_);
	// Configure maintenance (session cleaner) interval
	server_->maintenance_interval(maintenance_interval_sec_cli_);
	auto started = server_->start(server_port_, buffer_size_);
	if (started)
	{
		signals.async_wait([&](const boost::system::error_code&, int) { server_->stop(); });
		control.run();
	}
	else
	{
		Logger::handle().write(LogTypes::Error, std::format("server start failed: {}", started.error()));
	}
	server_.reset();

	Logger::handle().stop();
	Logger::destroy();

	return started ? 0 : 1;
}

auto parse_arguments(const ArgumentParser& arguments) -> bool
{
	if (arguments.to_string("--server_port"))
	{
		server_port_ = arguments.to_ushort("--server_port").value_or(0);
	}
	if (!server_port_)
	{
		std::cerr << "--server_port must be an integer from 1 to 65535.\n";
		return false;
	}

	heartbeat_enable_ = arguments.to_bool("--heartbeat_enable").value_or(heartbeat_enable_);
	if (!Samples::parse_count(arguments, "--heartbeat_interval", heartbeat_interval_sec_cli_)
		|| !Samples::parse_count(arguments, "--heartbeat_missed", heartbeat_missed_tolerance_cli_)
		|| !Samples::parse_count(arguments, "--maintenance_interval", maintenance_interval_sec_cli_))
	{
		return false;
	}
	heartbeat_interval_sec_cli_ = std::max<uint32_t>(1, heartbeat_interval_sec_cli_);
	heartbeat_missed_tolerance_cli_ = std::max<uint32_t>(1, heartbeat_missed_tolerance_cli_);
	maintenance_interval_sec_cli_ = std::max<uint32_t>(1, maintenance_interval_sec_cli_);

	return Samples::parse_log_levels(arguments, write_console_, write_file_) && Samples::parse_count(arguments, "--high_priority_count", high_priority_count_)
		   && Samples::parse_count(arguments, "--normal_priority_count", normal_priority_count_)
		   && Samples::parse_count(arguments, "--low_priority_count", low_priority_count_) && Samples::parse_count(arguments, "--write_interval", write_interval_);
}
