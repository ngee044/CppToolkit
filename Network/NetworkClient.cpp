#include "NetworkClient.h"

#include "Job.h"
#include "File.h"
#include "Logger.h"
#include "Combiner.h"
#include "Converter.h"
#include "ConnectionJob.h"
#include "ThreadWorker.h"

#include <format>

#include "boost/json.hpp"
#include "boost/json/parse.hpp"

#include <locale>
#include <string>
#include <expected>

using namespace Thread;
using namespace Utilities;

namespace Network
{
	NetworkClient::NetworkClient(const std::string& client_id, uint16_t high_priority_count, uint16_t normal_priority_count, uint16_t low_priority_count)
		: DataHandler(high_priority_count, normal_priority_count, low_priority_count), file_manager_(std::make_unique<FileManager>())
	{
		id(client_id);
		message_handlers_.insert({ DataModes::Connection, std::bind(&NetworkClient::received_connection, this, std::placeholders::_1) });
		message_handlers_.insert({ DataModes::Binary, std::bind(&NetworkClient::received_binary, this, std::placeholders::_1) });
		message_handlers_.insert({ DataModes::Message, std::bind(&NetworkClient::received_message, this, std::placeholders::_1) });
		message_handlers_.insert({ DataModes::File, std::bind(&NetworkClient::received_file, this, std::placeholders::_1) });
		file_manager_->received_files_callback(std::bind(&NetworkClient::received_files, this, std::placeholders::_1, std::placeholders::_2));
	}

	NetworkClient::~NetworkClient(void)
	{
		destroy_io_context();

		Logger::handle().write(LogTypes::Sequence, std::format("destroyed NetworkClient on {}", id()));
	}

	auto NetworkClient::get_ptr(void) -> std::shared_ptr<NetworkClient> { return shared_from_this(); }

	auto NetworkClient::start(const std::string& ip, uint16_t port, size_t socket_buffer_size) -> bool
	{
		std::scoped_lock start_lock(start_mutex_);
		{
			std::scoped_lock lock(mutex_);
			if (waiting_for_stop_ || (tearing_down_ && io_context_))
			{
				return false;
			}
			tearing_down_ = true;
		}
		destroy_io_context();
		condition(ConnectConditions::None);

		buffer_size(socket_buffer_size);
		if (auto created = create_io_context(); !created)
		{
			Logger::handle().write(LogTypes::Error, created.error());
			destroy_io_context();
			return false;
		}
		if (!create_socket(ip, port))
		{
			destroy_io_context();
			return false;
		}

		condition(ConnectConditions::Waiting);

		// The client joins its own I/O worker before releasing the context.
		set_self_guard(io_context_);
		read_start_code();

		request_connection();
		if (condition() == ConnectConditions::Expired)
		{
			destroy_io_context();
			return false;
		}

		auto pool = thread_pool();
		if (!pool)
		{
			destroy_io_context();
			return false;
		}
		file_manager_->thread_pool(pool);
		if (auto added = pool->add_worker(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::LongTerm })); !added)
		{
			Logger::handle().write(LogTypes::Error, added.error());
			destroy_io_context();
			return false;
		}
		if (!pool->push(std::make_shared<Job>(JobPriorities::LongTerm, [this] { return run(); }, "run", false)))
		{
			destroy_io_context();
			return false;
		}

		return true;
	}

	auto NetworkClient::wait_stop(uint32_t seconds) -> void
	{
		// A failed start must finish cleaning up before a waiter can register.
		std::unique_lock start_lock(start_mutex_);
		std::unique_lock lock(mutex_);
		start_lock.unlock();
		if (!io_context_)
		{
			return;
		}
		const auto current = io_context_;
		if (!tearing_down_)
		{
			waiting_for_stop_ = true;
			const auto requested = [&] { return tearing_down_ || io_context_ != current; };
			if (seconds == 0)
			{
				stop_condition_.wait(lock, requested);
			}
			else
			{
				stop_condition_.wait_for(lock, std::chrono::seconds(seconds), requested);
			}
		}
		if (io_context_ != current)
		{
			return;
		}
		if (!waiting_for_stop_)
		{
			// The owner of this shutdown joins the workers before releasing its context.
			stop_condition_.wait(lock, [&] { return io_context_ != current; });
			return;
		}
		tearing_down_ = true;
		waiting_for_stop_ = false;
		lock.unlock();
		condition(ConnectConditions::Expired, true);
		destroy_io_context();
	}

	auto NetworkClient::stop(void) -> void
	{
		{
			std::scoped_lock lock(start_mutex_, mutex_);
			if (!io_context_ || tearing_down_)
			{
				return;
			}
			tearing_down_ = true;
			if (waiting_for_stop_)
			{
				stop_condition_.notify_all();
				return;
			}
		}
		condition(ConnectConditions::Expired, true);
		destroy_io_context();
	}

	auto NetworkClient::register_key(const std::string& key) -> void { registered_key_ = key; }

	auto NetworkClient::received_connection_callback(const std::function<std::expected<void, std::string>(bool, bool)>& callback) -> void
	{
		received_connection_callback_ = callback;
	}

	auto NetworkClient::received_binary_callback(const std::function<std::expected<void, std::string>(const std::string&, const std::vector<uint8_t>&)>& callback) -> void
	{
		received_binary_callback_ = callback;
	}

	auto NetworkClient::received_message_callback(const std::function<std::expected<void, std::string>(const std::string&)>& callback) -> void
	{
		received_message_callback_ = callback;
	}

	auto NetworkClient::received_file_callback(const std::function<std::expected<void, std::string>(const std::string&, const std::vector<uint8_t>&)>& callback) -> void
	{
		received_file_callback_ = callback;
	}

	auto NetworkClient::received_files_callback(
		const std::function<std::expected<void, std::string>(const std::vector<std::string>&, const std::vector<std::pair<std::string, std::string>>&)>& callback) -> void
	{
		received_files_callback_ = callback;
	}

	auto NetworkClient::disconnected(bool by_itself) -> void
	{
#ifdef USE_ENCRYPT_MODULE
		key("");
		iv("");
#endif

		if (received_connection_callback_)
		{
			try
			{
				if (auto result = received_connection_callback_(false, by_itself); !result)
				{
					Logger::handle().write(LogTypes::Error, result.error());
				}
			}
			catch (const std::exception& error)
			{
				Logger::handle().write(LogTypes::Exception, std::format("disconnect callback failed: {}", error.what()));
			}
			catch (...)
			{
				Logger::handle().write(LogTypes::Exception, "disconnect callback failed");
			}
		}
	}

	auto NetworkClient::received_data(DataModes mode, const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		if (condition() == ConnectConditions::Expired)
		{
			return std::unexpected("the line has expired");
		}

		auto iter = message_handlers_.find(mode);
		if (iter == message_handlers_.end())
		{
			return std::unexpected("there is no matched mode");
		}

		return iter->second(data);
	}

	auto NetworkClient::request_connection(void) -> void
	{
		boost::json::object message{ { "id", id() }, { "sub_id", sub_id() }, { "registered_key", registered_key_ }, { "condition", true } };

		if (auto result = send(DataModes::Connection, Converter::to_array(boost::json::serialize(message))); !result)
		{
			Logger::handle().write(LogTypes::Error, result.error());
			condition(ConnectConditions::Expired);
		}
	}

	auto NetworkClient::create_io_context(void) -> std::expected<void, std::string>
	{
		{
			std::scoped_lock lock(mutex_);
			tearing_down_ = false;
			io_context_ = std::make_shared<boost::asio::io_context>();
		}
		return create_thread_pool(std::format("ThreadPool on NetworkClient on {}", id()));
	}

	auto NetworkClient::destroy_io_context(void) -> void
	{
		Logger::handle().write(LogTypes::Sequence, "attempt to call destroy_io_context on NetworkClient");

		auto pool = thread_pool();
		if (pool)
		{
			pool->lock(true);
			pool.reset();
		}

		if (io_context_ != nullptr)
		{
			io_context_->stop();
		}

		destroy_socket();
		destroy_thread_pool();
		file_manager_->thread_pool(nullptr);
		std::scoped_lock lock(mutex_);
		io_context_.reset();
		stop_condition_.notify_all();
	}

	auto NetworkClient::create_socket(const std::string& ip, uint16_t port) -> bool
	{
		destroy_socket();

		auto current_socket = std::make_shared<boost::asio::ip::tcp::socket>(*io_context_);

		try
		{
			current_socket->open(boost::asio::ip::tcp::v4());
			current_socket->bind(boost::asio::ip::tcp::endpoint(boost::asio::ip::tcp::v4(), 0));

			// make_address only parses numeric literals, so a host name (docker service name, DNS entry)
			// has to go through the resolver
			boost::system::error_code address_error;
			auto address = boost::asio::ip::make_address(ip, address_error);
			if (!address_error)
			{
				current_socket->connect(boost::asio::ip::tcp::endpoint(address, port));
			}
			else
			{
				boost::asio::ip::tcp::resolver resolver(*io_context_);
				auto endpoints = resolver.resolve(boost::asio::ip::tcp::v4(), ip, std::to_string(port));
				current_socket->connect(*endpoints.begin());
			}

			current_socket->set_option(boost::asio::ip::tcp::no_delay(true));
			current_socket->set_option(boost::asio::socket_base::keep_alive(true));
		}
		catch (const std::overflow_error& message)
		{
			destroy_socket();
			Logger::handle().write(LogTypes::Exception, std::format("cannot create socket on NetworkClient on {} => {}:{} {}", id(), ip, port, message.what()));

			return false;
		}
		catch (const std::runtime_error& message)
		{
			destroy_socket();
			Logger::handle().write(LogTypes::Exception, std::format("cannot create socket on NetworkClient on {} => {}:{} {}", id(), ip, port, message.what()));

			return false;
		}
		catch (const std::exception& message)
		{
			destroy_socket();
			Logger::handle().write(LogTypes::Exception, std::format("cannot create socket on NetworkClient on {} => {}:{} {}", id(), ip, port, message.what()));

			return false;
		}
		catch (...)
		{
			destroy_socket();
			Logger::handle().write(LogTypes::Exception, std::format("cannot create socket on NetworkClient on {} => {}:{} unexpected error", id(), ip, port));

			return false;
		}

		socket(current_socket);

		return true;
	}

	auto NetworkClient::run(void) -> std::expected<void, std::string>
	{
		Logger::handle().write(LogTypes::Information, std::format("started io_context on NetworkClient on {}", id()));

		try
		{
			io_context_->run();
		}
		catch (const std::overflow_error& message)
		{
			return std::unexpected(std::format("restart io_context on NetworkClient for {} => {}", id(), message.what()));
		}
		catch (const std::runtime_error& message)
		{
			return std::unexpected(std::format("restart io_context on NetworkClient for {} => {}", id(), message.what()));
		}
		catch (const std::exception& message)
		{
			return std::unexpected(std::format("restart io_context on NetworkClient for {} => {}", id(), message.what()));
		}
		catch (...)
		{
			return std::unexpected(std::format("restart io_context on NetworkClient for {} => unexpected error", id()));
		}

		Logger::handle().write(LogTypes::Debug, std::format("stopped io_context on NetworkClient for {}", id()));

		return {};
	}

	auto NetworkClient::received_connection(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		if (condition() != ConnectConditions::Waiting)
		{
			return std::unexpected("the line is not waiting for connection");
		}

		if (data.empty())
		{
			return std::unexpected("received empty data for connection");
		}

		boost::json::object received_message;
		try
		{
			received_message = boost::json::parse(Converter::to_string(data)).as_object();
		}
		catch (const std::exception& e)
		{
			Logger::handle().write(LogTypes::Error, std::format("invalid connection json on client: {}", e.what()));
			return std::unexpected("invalid connection json");
		}

		if (!received_message.if_contains("id") || !received_message.at("id").is_string())
		{
			return std::unexpected("invalid connection response: missing id");
		}
		if (!received_message.if_contains("sub_id") || !received_message.at("sub_id").is_string())
		{
			return std::unexpected("invalid connection response: missing sub_id");
		}

		if (!received_message.if_contains("condition") || !received_message.at("condition").is_bool() || !received_message.at("condition").as_bool())
		{
			condition(ConnectConditions::Expired);
			return std::unexpected("connection has expired by server");
		}

#ifdef USE_ENCRYPT_MODULE
		if (!received_message.if_contains("encrypt_mode") || !received_message.at("encrypt_mode").is_bool() || !received_message.if_contains("key")
			|| !received_message.at("key").is_string() || !received_message.if_contains("iv") || !received_message.at("iv").is_string())
		{
			condition(ConnectConditions::Expired);
			return std::unexpected("invalid connection response: missing encryption settings");
		}
		key(received_message.at("key").as_string().c_str());
		iv(received_message.at("iv").as_string().c_str());
		encrypt_mode(received_message.at("encrypt_mode").as_bool());
#endif
		server_id_ = received_message.at("id").as_string();
		sub_id(received_message.at("sub_id").as_string().c_str());
		Logger::handle().write(LogTypes::Debug, std::format("received connection message: ({})", server_id_));
		{
			std::scoped_lock lock(mutex_);
			if (tearing_down_ || !finish_handshake(ConnectConditions::Confirmed))
			{
				return std::unexpected("the connection has expired");
			}
		}

		if (received_connection_callback_)
		{
			auto pool = thread_pool();
			if (pool)
			{
				pool->push(std::dynamic_pointer_cast<Job>(std::make_shared<ConnectionJob>(true, true, received_connection_callback_)));
			}
		}

		return {};
	}

	auto NetworkClient::received_binary(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		if (condition() != ConnectConditions::Confirmed)
		{
			condition(ConnectConditions::Expired);

			return std::unexpected("cannot handle binary message until receiving confirm message related to connection.");
		}

		if (data.empty())
		{
			return std::unexpected("cannot handle empty message.");
		}

		size_t index = 0;
		auto message = Converter::to_string(Combiner::divide(data, index));
		auto binary = Combiner::divide(data, index);
		if (binary.empty())
		{
			return std::unexpected("cannot handle empty binary message.");
		}

		if (received_binary_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle binary data");
		}

		return received_binary_callback_(message, binary);
	}

	auto NetworkClient::received_message(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		if (condition() != ConnectConditions::Confirmed)
		{
			condition(ConnectConditions::Expired);

			return std::unexpected("cannot handle normal message until receiving confirm message related to connection.");
		}

		if (data.empty())
		{
			return std::unexpected("cannot handle empty message.");
		}

		auto msg = Converter::to_string(data);
		// Heartbeat handling: reply pong (optional) and swallow regardless of user callback presence
		if (msg.rfind("heartbeat:ping", 0) == 0)
		{
			Logger::handle().write(LogTypes::Debug, std::format("received heartbeat:ping from server [{}:{}]", id(), sub_id()));
			if (auto_pong_enabled_)
			{
				send_message("heartbeat:pong");
			}
			return {};
		}
		if (msg.rfind("heartbeat:pong", 0) == 0)
		{
			Logger::handle().write(LogTypes::Debug, std::format("received heartbeat:pong from server [{}:{}]", id(), sub_id()));
			return {};
		}

		if (received_message_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle message data");
		}

		return received_message_callback_(msg);
	}

	auto NetworkClient::received_file(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		return handle_file(data, *file_manager_,
						   [this](const std::string& message, const std::vector<uint8_t>& path)
						   {
							   if (received_file_callback_)
							   {
								   received_file_callback_(message, path);
							   }
						   });
	}

	auto NetworkClient::received_files(const std::vector<std::string>& failures, const std::vector<std::pair<std::string, std::string>>& successes)
		-> std::expected<void, std::string>
	{
		if (received_files_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle received files");
		}

		return received_files_callback_(failures, successes);
	}
}
