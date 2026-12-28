#include "NetworkSession.h"

#include "Job.h"
#include "File.h"
#include "Logger.h"
#include "Combiner.h"
#include "Converter.h"
#include "Generator.h"
#include "Encryptor.h"

#include <algorithm>
#include <format>

#include "boost/json.hpp"
#include <boost/asio/steady_timer.hpp>

#include <locale>
#include <expected>
#include <filesystem>
#include <string_view>

using namespace Thread;
using namespace Utilities;

namespace Network
{
	static const std::string k_heartbeat_ping = "heartbeat:ping";
	static const std::string k_heartbeat_pong = "heartbeat:pong";

#ifdef USE_ENCRYPT_MODULE
	NetworkSession::NetworkSession(const std::string& session_id,
								   bool encrypt,
								   uint16_t high_priority_count,
								   uint16_t normal_priority_count,
								   uint16_t low_priority_count,
								   bool heartbeat_enabled,
								   uint32_t heartbeat_interval_sec)
#else
	NetworkSession::NetworkSession(const std::string& session_id,
								   uint16_t high_priority_count,
								   uint16_t normal_priority_count,
								   uint16_t low_priority_count,
								   bool heartbeat_enabled,
								   uint32_t heartbeat_interval_sec)
#endif
		: DataHandler(high_priority_count, normal_priority_count, low_priority_count)
		, session_id_(0)
		, state_(SessionState::Create)
		, server_id_(session_id)
		, registered_key_("")
		, file_manager_(std::make_unique<FileManager>())
		, stopped_(false)
		, heartbeat_enabled_(heartbeat_enabled)
		, heartbeat_interval_sec_(heartbeat_interval_sec)
	{
		id("unauthorized_client");
		sub_id(Generator::guid());

#ifdef USE_ENCRYPT_MODULE
		encrypt_mode(encrypt);
#endif

		message_handlers_.insert({ DataModes::Connection, std::bind(&NetworkSession::received_connection, this, std::placeholders::_1) });
		message_handlers_.insert({ DataModes::Binary, std::bind(&NetworkSession::received_binary, this, std::placeholders::_1) });
		message_handlers_.insert({ DataModes::Message, std::bind(&NetworkSession::received_message, this, std::placeholders::_1) });
		message_handlers_.insert({ DataModes::File, std::bind(&NetworkSession::received_file, this, std::placeholders::_1) });
		file_manager_->received_files_callback(std::bind(&NetworkSession::received_files, this, std::placeholders::_1, std::placeholders::_2));
	}

	NetworkSession::~NetworkSession(void)
	{
		stop();

		Logger::handle().write(LogTypes::Sequence, std::format("destroyed NetworkSession on {}", id()));
	}

	auto NetworkSession::session_id(void) const -> SessionId
	{
		std::scoped_lock lock(mutex_);
		return session_id_;
	}

	auto NetworkSession::state(void) const -> SessionState
	{
		std::scoped_lock lock(mutex_);
		return state_;
	}

	auto NetworkSession::session_id(SessionId id) -> void
	{
		std::scoped_lock<std::mutex> lock(mutex_);
		session_id_ = id;
	}

	auto NetworkSession::get_ptr(void) -> std::shared_ptr<NetworkSession> { return shared_from_this(); }

	auto NetworkSession::heartbeat(bool enable, uint32_t interval_sec) -> void
	{
		heartbeat_enabled_ = enable;
		heartbeat_interval_sec_ = interval_sec == 0 ? 1 : interval_sec;
	}

	auto NetworkSession::set_max_missed_heartbeats(uint32_t count) -> void
	{
		// Minimum of 1 to avoid immediate expiration
		max_missed_heartbeats_ = count == 0 ? 1 : count;
	}

	auto NetworkSession::start(std::shared_ptr<boost::asio::ip::tcp::socket> connected_socket, size_t socket_buffer_size) -> void
	{
		// The caller owns the I/O context, so stopping the session cannot join its active handlers.
		std::scoped_lock completion_lock(io_completion_mutex_);
		{
			std::scoped_lock<std::mutex> lock(mutex_);
			stopped_ = false;
			state_ = SessionState::Handshaking;
		}
		condition(ConnectConditions::None);

		if (connected_socket == nullptr)
		{
			return;
		}

		buffer_size(socket_buffer_size);

		connected_socket->set_option(boost::asio::ip::tcp::no_delay(true));
		connected_socket->set_option(boost::asio::socket_base::keep_alive(true));

		socket(connected_socket);
		set_self_guard(shared_from_this());
		condition(ConnectConditions::Waiting);

		if (auto started = create_thread_pool(std::format("ThreadPool on NetworkSession on {}", id())); !started)
		{
			Logger::handle().write(LogTypes::Error, started.error());
			stop();
			return;
		}

		file_manager_->thread_pool(thread_pool());

		// Start handshake timeout timer (10s)
		try
		{
			auto s = strand();
			if (s)
			{
				handshake_timer_ = std::make_shared<boost::asio::steady_timer>(*s);
			}
			else
			{
				auto ex = socket()->get_executor();
				handshake_timer_ = std::make_shared<boost::asio::steady_timer>(ex);
			}
			handshake_timer_->expires_after(std::chrono::seconds(10));
			auto self = shared_from_this();
			handshake_timer_->async_wait(
				[self, connected_socket](const boost::system::error_code& ec)
				{
					std::scoped_lock completion_lock(self->io_completion_mutex_);
					if (ec == boost::asio::error::operation_aborted || self->socket() != connected_socket)
					{
						return;
					}
					// If not authenticated yet, expire the connection
					if (self->finish_handshake(ConnectConditions::Expired))
					{
						Utilities::Logger::handle().write(Utilities::LogTypes::Debug, std::format("handshake timeout on session [{}:{}]", self->id(), self->sub_id()));
					}
				});
		}
		catch (...)
		{
			handshake_timer_.reset();
		}

		read_start_code();
	}

	auto NetworkSession::stop(void) -> void
	{
		if (stopped_.exchange(true))
		{
			return;
		}
		{
			std::scoped_lock<std::mutex> lock(mutex_);
			state_ = SessionState::Closing;
			if (heartbeat_timer_)
			{
				heartbeat_timer_->cancel();
				heartbeat_timer_.reset();
			}
			if (handshake_timer_)
			{
				handshake_timer_->cancel();
				handshake_timer_.reset();
			}
		}
		condition(ConnectConditions::Expired, true);
		destroy_socket();
		destroy_thread_pool();
		file_manager_->thread_pool(nullptr);

		{
			std::scoped_lock<std::mutex> lock(mutex_);
			state_ = SessionState::Closed;
		}
	}

	auto NetworkSession::register_key(const std::string& key) -> void { registered_key_ = key; }

	auto NetworkSession::received_connection_callback(const std::function<std::expected<void, std::string>(const std::vector<uint8_t>&)>& callback) -> void
	{
		received_connection_callback_ = callback;
	}

	auto NetworkSession::received_binary_callback(
		const std::function<std::expected<void, std::string>(const std::string&, const std::string&, const std::string&, const std::vector<uint8_t>&)>& callback) -> void
	{
		received_binary_callback_ = callback;
	}

	auto NetworkSession::received_message_callback(
		const std::function<std::expected<void, std::string>(const std::string&, const std::string&, const std::string&)>& callback) -> void
	{
		received_message_callback_ = callback;
	}

	auto NetworkSession::received_file_callback(
		const std::function<std::expected<void, std::string>(const std::string&, const std::string&, const std::string&, const std::vector<uint8_t>&)>& callback) -> void
	{
		received_file_callback_ = callback;
	}

	auto NetworkSession::received_files_callback(
		const std::function<std::expected<void, std::string>(
			const std::string&, const std::string&, const std::vector<std::string>&, const std::vector<std::pair<std::string, std::string>>&)>& callback) -> void
	{
		received_files_callback_ = callback;
	}

	auto NetworkSession::disconnected(bool by_itself) -> void
	{
		// During an explicit stop() the thread pool and socket are about to be torn
		// down, so do not enqueue a new response_connection send onto the dying pool.
		if (stopped_.load())
		{
			return;
		}

		if (auto notified = response_connection(false); !notified)
		{
			// Let maintenance reclaim the session if the server cannot be notified.
			std::scoped_lock lock(mutex_);
			if (!stopped_)
			{
				state_ = SessionState::Closing;
			}
		}
	}

	auto NetworkSession::received_connection(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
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
			Utilities::Logger::handle().write(Utilities::LogTypes::Error, std::format("invalid connection json: {}", e.what()));
			return std::unexpected("invalid connection json");
		}

		const auto* client_id = received_message.if_contains("id");
		if (!client_id || !client_id->is_string() || client_id->as_string().empty()
			|| std::ranges::any_of(client_id->as_string(), [](unsigned char c) { return c < 0x20 || c == 0x7f; }))
		{
			condition(ConnectConditions::Expired);
			return std::unexpected("invalid connection message: invalid client id");
		}

		id(std::string(client_id->as_string()));

		Logger::handle().write(LogTypes::Debug, std::format("received connection message from NetworkClient: ({})", id()));

		const auto* registration = received_message.if_contains("registered_key");
		if (!registration || !registration->is_string() || std::string_view(registration->as_string().data(), registration->as_string().size()) != registered_key_)
		{
			Logger::handle().write(LogTypes::Warning, std::format("the registered key of the NetworkClient is not compatible with the server: ({})", id()));

			condition(ConnectConditions::Expired);

			return std::unexpected("registered key does not match");
		}

		auto response = response_connection(true);
		if (!response)
		{
			condition(ConnectConditions::Expired);
		}
		return response;
	}

	auto NetworkSession::received_binary(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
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
			Logger::handle().write(LogTypes::Warning, std::format("no binary-callback on [{}:{}] state:{}", id(), sub_id(), to_string(state())));
			return std::unexpected("there is no callback to handle binary data");
		}

		return received_binary_callback_(id(), sub_id(), message, binary);
	}

	auto NetworkSession::received_data(DataModes mode, const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		auto iter = message_handlers_.find(mode);
		if (iter == message_handlers_.end())
		{
			return std::unexpected("there is no matched mode");
		}

		return iter->second(data);
	}

	auto NetworkSession::received_message(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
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

		if (received_message_callback_ == nullptr)
		{
			Logger::handle().write(LogTypes::Warning, std::format("no message-callback on [{}:{}] state:{}", id(), sub_id(), to_string(state())));
			return std::unexpected("there is no callback to handle message data");
		}

		auto msg = Converter::to_string(data);
		// Heartbeat handling
		if (msg.rfind(k_heartbeat_ping, 0) == 0)
		{
			Logger::handle().write(LogTypes::Debug, std::format("received heartbeat:ping from [{}:{}]", id(), sub_id()));
			// Reply pong and swallow
			send_message(k_heartbeat_pong);
			return {};
		}
		if (msg.rfind(k_heartbeat_pong, 0) == 0)
		{
			Logger::handle().write(LogTypes::Debug, std::format("received heartbeat:pong from [{}:{}]", id(), sub_id()));
			last_pong_at_.store(std::chrono::steady_clock::now().time_since_epoch().count());
			return {};
		}

		return received_message_callback_(id(), sub_id(), msg);
	}

	auto NetworkSession::received_file(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		return handle_file(data, *file_manager_,
						   [this](const std::string& message, const std::vector<uint8_t>& path)
						   {
							   if (received_file_callback_)
							   {
								   received_file_callback_(id(), sub_id(), message, path);
							   }
						   });
	}

	auto NetworkSession::received_files(const std::vector<std::string>& failures, const std::vector<std::pair<std::string, std::string>>& successes)
		-> std::expected<void, std::string>
	{
		if (received_files_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle received files");
		}

		return received_files_callback_(id(), sub_id(), failures, successes);
	}

	auto NetworkSession::response_connection(bool condition) -> std::expected<void, std::string>
	{
		// A remote close can race the last step of approval. Preserve the order in the server queue.
		std::scoped_lock event_lock(connection_event_mutex_);
#ifdef USE_ENCRYPT_MODULE
		if (condition && encrypt_mode())
		{
			auto value = Encryptor::create_key();

			key(value.first);
			iv(value.second);
		}
#endif

		boost::json::object message{ { "id", id() },
									 { "sub_id", sub_id() },
#ifdef USE_ENCRYPT_MODULE
									 { "key", key() },
									 { "iv", iv() },
									 { "encrypt_mode", encrypt_mode() },
#endif
									 { "condition", condition } };

		auto array_data = Converter::to_array(boost::json::serialize(message));

		if (condition)
		{
			{
				std::scoped_lock lock(mutex_);
				// A zero cancellation count means the timeout handler may already be queued.
				if (stopped_ || (handshake_timer_ && handshake_timer_->cancel() == 0))
				{
					return std::unexpected("the connection has expired");
				}
				handshake_timer_.reset();
			}
			// Queue the handshake before a broadcast can observe a confirmed session.
			if (auto result = send(DataModes::Connection, array_data); !result)
			{
				return result;
			}
			{
				std::scoped_lock lock(mutex_);
				if (stopped_ || !finish_handshake(ConnectConditions::Confirmed))
				{
					return std::unexpected("the connection has expired");
				}
				state_ = SessionState::Authenticated;
			}
			if (heartbeat_enabled_)
			{
				last_pong_at_.store(std::chrono::steady_clock::now().time_since_epoch().count());
				start_heartbeat();
			}
		}
		// NetworkServer already queues the notification on its own worker.
		if (!server_managed_)
		{
			if (auto pool = thread_pool())
			{
				return pool->push(std::make_shared<Job>(JobPriorities::Normal, array_data, received_connection_callback_, "received_connection_job"));
			}
		}

		if (received_connection_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle connection");
		}

		return received_connection_callback_(array_data);
	}

	auto NetworkSession::start_heartbeat(void) -> void
	{
		try
		{
			auto s = strand();
			auto sock = socket();
			std::scoped_lock lock(mutex_);
			if (stopped_ || !sock || condition() != ConnectConditions::Confirmed)
			{
				return;
			}
			if (s)
			{
				heartbeat_timer_ = std::make_shared<boost::asio::steady_timer>(*s);
			}
			else
			{
				auto ex = sock->get_executor();
				heartbeat_timer_ = std::make_shared<boost::asio::steady_timer>(ex);
			}
			heartbeat_timer_->expires_after(std::chrono::seconds(heartbeat_interval_sec_));
			auto self = shared_from_this();
			heartbeat_timer_->async_wait(
				[self, sock](const boost::system::error_code& ec)
				{
					std::scoped_lock completion_lock(self->io_completion_mutex_);
					if (ec == boost::asio::error::operation_aborted || self->socket() != sock)
					{
						return;
					}
					if (self->condition() == ConnectConditions::Expired)
					{
						return;
					}
					// Check missed heartbeats
					auto now = std::chrono::steady_clock::now();
					std::chrono::steady_clock::time_point last_pong{ std::chrono::steady_clock::duration(self->last_pong_at_.load()) };
					auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - last_pong).count();
					if (elapsed >= static_cast<long long>(self->heartbeat_interval_sec_) * self->max_missed_heartbeats_)
					{
						Utilities::Logger::handle().write(Utilities::LogTypes::Error,
														  std::format("heartbeat timeout on [{}:{}], elapsed {}s >= {}s; expiring", self->id(), self->sub_id(), elapsed,
																	  static_cast<long long>(self->heartbeat_interval_sec_) * self->max_missed_heartbeats_));
						self->condition(ConnectConditions::Expired);
						return;
					}

					Utilities::Logger::handle().write(Utilities::LogTypes::Debug, std::format("send heartbeat:ping to [{}:{}]", self->id(), self->sub_id()));
					self->send_message(k_heartbeat_ping);
					// reschedule
					self->start_heartbeat();
				});
		}
		catch (...)
		{
			// ignore heartbeat init failure
		}
	}
}
