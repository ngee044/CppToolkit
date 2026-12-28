// NetworkClientSample.cpp : This file contains the 'main' function. Program
// execution begins and ends there.
//

#include <iostream>

#include "ArgumentParser.h"
#include "SampleOptions.h"
#include "Converter.h"
#include "Logger.h"
#include "NetworkClient.h"

#include <expected>
#include <filesystem>
#include <format>

#include <memory>
#include <atomic>
#include <chrono>
#include <csignal>
#include <boost/asio/signal_set.hpp>
#include <string>

using namespace Network;
using namespace Utilities;

auto parse_arguments(const ArgumentParser& arguments) -> bool;

std::shared_ptr<NetworkClient> client_ = nullptr;

#ifdef _DEBUG
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Packet;
#else
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Information;
#endif
std::string server_ip_ = "127.0.0.1";
uint16_t server_port_ = 9090;
size_t buffer_size_ = 1024;
uint16_t high_priority_count_ = 3;
uint16_t normal_priority_count_ = 3;
uint16_t low_priority_count_ = 3;
uint16_t write_interval_ = 1000;

bool pong_enable_ = true;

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

	Logger::handle().start("NetworkClientSample");

	boost::asio::io_context control;
	boost::asio::signal_set signals(control, SIGINT, SIGTERM);
	std::atomic_bool exit_requested{ false };
	signals.async_wait([&](const boost::system::error_code&, int) { exit_requested = true; });

	while (!exit_requested)
	{
		client_ = std::make_shared<NetworkClient>("SampleClient", high_priority_count_, normal_priority_count_, low_priority_count_);

		client_->register_key("test_key");
		client_->auto_pong(pong_enable_);
		client_->received_connection_callback(
			[&](bool condition, bool by_itself) -> std::expected<void, std::string>
			{
				if (client_ == nullptr)
				{
					return std::unexpected("client has no handle");
				}

				Logger::handle().write(LogTypes::Information, std::format("received condition of connection: {}, by itself: {}", condition, by_itself));

				if (!condition)
				{
					if (by_itself)
					{
						exit_requested = true;
					}
					control.stop();

					return std::unexpected("client has no connection");
				}

				return client_->send_message("echo");
			});
		client_->received_message_callback(
			[](const std::string& message) -> std::expected<void, std::string>
			{
				if (client_ == nullptr)
				{
					return std::unexpected("client has no handle");
				}

				return client_->send_binary(Converter::to_array("send_binary"), message);
			});
		client_->received_binary_callback(
			[](const std::string& message, const std::vector<uint8_t>& data) -> std::expected<void, std::string>
			{
				if (client_ == nullptr)
				{
					return std::unexpected("client has no handle");
				}

				Logger::handle().write(LogTypes::Information, std::format("received_binary: {}", message));

				return client_->send_message(message);
			});
		client_->received_file_callback(
			[](const std::string& message, const std::vector<uint8_t>& file_path) -> std::expected<void, std::string>
			{
				std::error_code error;
				std::filesystem::remove(Converter::to_string(file_path), error);
				if (error)
				{
					Logger::handle().write(LogTypes::Warning, std::format("cannot remove received file: {}", error.message()));
				}
				if (client_ == nullptr)
				{
					return std::unexpected("client has no handle");
				}

				Logger::handle().write(LogTypes::Information, std::format("received_file: {}", message));

				return client_->send_message(message);
			});
		client_->received_files_callback(
			[](const std::vector<std::string>& failures, const std::vector<std::pair<std::string, std::string>>& successes) -> std::expected<void, std::string>
			{
				if (client_ == nullptr)
				{
					return std::unexpected("client has no handle");
				}

				return {};
			});

		if (client_->start(server_ip_, server_port_, buffer_size_))
		{
			// Join the workers on the main thread, including after a remote disconnect.
			control.run();
			client_->stop();
			control.restart();
		}

		client_.reset();
		if (!exit_requested)
		{
			Logger::handle().write(LogTypes::Error, std::format("cannot connect to server : {}:{}", server_ip_, server_port_));
			control.run_for(std::chrono::seconds(1));
		}
	}

	Logger::handle().stop();
	Logger::destroy();

	return 0;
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

	server_ip_ = arguments.to_string("--server_ip").value_or(server_ip_);
	pong_enable_ = arguments.to_bool("--pong_enable").value_or(pong_enable_);

	return Samples::parse_log_levels(arguments, write_console_, write_file_) && Samples::parse_count(arguments, "--high_priority_count", high_priority_count_)
		   && Samples::parse_count(arguments, "--normal_priority_count", normal_priority_count_)
		   && Samples::parse_count(arguments, "--low_priority_count", low_priority_count_) && Samples::parse_count(arguments, "--write_interval", write_interval_);
}
