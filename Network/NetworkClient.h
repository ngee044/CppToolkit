#pragma once

#include "FileManager.h"
#include "DataHandler.h"

#include <map>
#include <mutex>
#include <condition_variable>
#include <memory>
#include <thread>
#include <optional>
#include <expected>

namespace Network
{
	class NetworkClient : public std::enable_shared_from_this<NetworkClient>, public DataHandler
	{
	public:
		NetworkClient(const std::string& client_id, uint16_t high_priority_count = 3, uint16_t normal_priority_count = 3, uint16_t low_priority_count = 3);
		virtual ~NetworkClient(void);

		auto get_ptr(void) -> std::shared_ptr<NetworkClient>;

		// Control automatic pong reply to server heartbeat ping (default: true)
		auto auto_pong(bool enable) -> void { auto_pong_enabled_ = enable; }

		auto start(const std::string& ip, uint16_t port, size_t socket_buffer_size) -> bool;
		auto wait_stop(uint32_t seconds = 0) -> void;
		auto stop(void) -> void;

		auto register_key(const std::string& key) -> void;

		auto received_connection_callback(const std::function<std::expected<void, std::string>(bool, bool)>& callback) -> void;
		auto received_binary_callback(const std::function<std::expected<void, std::string>(const std::string&, const std::vector<uint8_t>&)>& callback) -> void;
		auto received_message_callback(const std::function<std::expected<void, std::string>(const std::string&)>& callback) -> void;
		auto received_file_callback(const std::function<std::expected<void, std::string>(const std::string&, const std::vector<uint8_t>&)>& callback) -> void;
		auto received_files_callback(
			const std::function<std::expected<void, std::string>(const std::vector<std::string>&, const std::vector<std::pair<std::string, std::string>>&)>& callback)
			-> void;

	protected:
		auto disconnected(bool by_itself) -> void override;
		auto received_data(DataModes mode, const std::vector<uint8_t>& data) -> std::expected<void, std::string> override;
		auto request_connection(void) -> void;
		auto run(void) -> std::expected<void, std::string>;

	private:
		auto create_io_context(void) -> std::expected<void, std::string>;
		auto destroy_io_context(void) -> void;

		auto create_socket(const std::string& ip, uint16_t port) -> bool;

		auto received_connection(const std::vector<uint8_t>& data) -> std::expected<void, std::string>;
		auto received_binary(const std::vector<uint8_t>& data) -> std::expected<void, std::string>;
		auto received_message(const std::vector<uint8_t>& data) -> std::expected<void, std::string>;
		auto received_file(const std::vector<uint8_t>& data) -> std::expected<void, std::string>;
		auto received_files(const std::vector<std::string>& failures, const std::vector<std::pair<std::string, std::string>>& successes)
			-> std::expected<void, std::string>;

	private:
		std::string server_id_;
		std::string registered_key_;

		std::unique_ptr<FileManager> file_manager_;

		std::shared_ptr<boost::asio::io_context> io_context_;
		std::map<DataModes, const std::function<std::expected<void, std::string>(const std::vector<uint8_t>&)>> message_handlers_;

		std::mutex start_mutex_;
		std::condition_variable stop_condition_;
		bool waiting_for_stop_ = false;
		bool tearing_down_ = false;

		std::function<std::expected<void, std::string>(bool, bool)> received_connection_callback_;
		std::function<std::expected<void, std::string>(const std::string&)> received_message_callback_;
		std::function<std::expected<void, std::string>(const std::string&, const std::vector<uint8_t>&)> received_file_callback_;
		std::function<std::expected<void, std::string>(const std::string&, const std::vector<uint8_t>&)> received_binary_callback_;
		std::function<std::expected<void, std::string>(const std::vector<std::string>&, const std::vector<std::pair<std::string, std::string>>&)>
			received_files_callback_;

		bool auto_pong_enabled_ = true;
	};
}
