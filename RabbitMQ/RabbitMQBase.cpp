#include "RabbitMQBase.h"

#include "Job.h"
#include "Logger.h"
#include "ThreadWorker.h"

#include <chrono>
#include <format>
#include <set>

#ifdef _WIN32
#include "winsock.h"
#endif

#include <future>

using namespace Thread;
using namespace Utilities;

#ifndef RABBITMQ_SSL_AVAILABLE
#define RABBITMQ_SSL_AVAILABLE 0
#endif

namespace RabbitMQ
{
	namespace
	{
		constexpr timeval operation_timeout{ 10, 0 };

		auto to_string(amqp_bytes_t bytes) -> std::string { return bytes.len == 0 ? std::string{} : std::string(static_cast<const char*>(bytes.bytes), bytes.len); }

		class ConnectionGuard
		{
		public:
			explicit ConnectionGuard(amqp_connection_state_t conn) : conn_(conn) {}
			~ConnectionGuard()
			{
				if (conn_ != nullptr)
				{
					amqp_destroy_connection(conn_);
				}
			}

			ConnectionGuard(const ConnectionGuard&) = delete;
			auto operator=(const ConnectionGuard&) -> ConnectionGuard& = delete;

			auto get() const -> amqp_connection_state_t { return conn_; }
			auto release() -> amqp_connection_state_t
			{
				auto conn = conn_;
				conn_ = nullptr;
				return conn;
			}

		private:
			amqp_connection_state_t conn_;
		};
	}

	RabbitMQBase::RabbitMQBase(const std::string& host, int port, const std::string& user_name, const std::string& password, const SSLOptions& ssl_options)
		: port_(port)
		, host_(host)
		, user_name_(user_name)
		, password_(password)
		, ssl_options_(ssl_options)
		, conn_(nullptr)
		, continue_receiving_(false)
		, thread_pool_(nullptr)
		, consume_information_container_(nullptr)
	{
	}

	RabbitMQBase::~RabbitMQBase() { stop(); }

	auto RabbitMQBase::start() -> std::expected<void, std::string>
	{
		stop();
		return start_thread_pool();
	}

	auto RabbitMQBase::start_thread_pool() -> std::expected<void, std::string>
	{
		auto created = create_thread_pool();
		if (!created)
		{
			return std::unexpected(created.error());
		}

		auto started = thread_pool_->start();
		if (!started)
		{
			return std::unexpected(started.error());
		}

		std::scoped_lock lock(mutex_);
		stop_promise_ = std::make_unique<std::promise<void>>();
		return {};
	}

	auto RabbitMQBase::wait_stop() -> std::expected<void, std::string>
	{
		{
			std::scoped_lock lock(mutex_);
			if (stop_future_.valid())
			{
				return std::unexpected("already waiting for stop");
			}
			if (!stop_promise_)
			{
				return {};
			}
			stop_future_ = stop_promise_->get_future();
		}
		stop_future_.wait();
		std::scoped_lock lock(mutex_);
		stop_future_ = {};
		return {};
	}

	auto RabbitMQBase::stop_receiving(void) -> void
	{
		{
			std::scoped_lock lock(mutex_);
			continue_receiving_.store(false);
		}
		retry_condition_.notify_all();
	}

	auto RabbitMQBase::stop() -> void
	{
		stop_receiving();
		destroy_thread_pool();
		basic_disconnect();

		std::scoped_lock lock(mutex_);
		if (stop_promise_)
		{
			stop_promise_->set_value();
			stop_promise_.reset();
		}
	}

	auto RabbitMQBase::basic_publish(int target_channel_id,
									 const std::string& exchange,
									 const std::string& routing_key,
									 const std::string& message,
									 const std::string& exchange_mode,
									 const std::string& content_type,
									 DeliveryMode delivery_mode,
									 bool use_confirm_select,
									 const std::optional<uint32_t>& expiration_millisecond) -> std::expected<void, std::string>
	{
		Logger::handle().write(LogTypes::Sequence, std::format("attempt to publish message: routing_key[{}] => {} bytes", routing_key, message.length()));

		if (exchange_mode.empty() && (routing_key.empty() || routing_key.contains('\0')))
		{
			return std::unexpected("invalid queue name");
		}

		ConnectionGuard connection_guard(amqp_new_connection());
		auto conn = connection_guard.get();

		std::string socket_type = "";
		auto created_socket = create_socket(conn, socket_type);
		if (!created_socket)
		{
			return std::unexpected(created_socket.error());
		}

		auto logged_in = login(conn, created_socket.value(), socket_type, 0);
		if (!logged_in)
		{
			return logged_in;
		}

		amqp_channel_open(conn, target_channel_id);
		auto reply = amqp_get_rpc_reply(conn);
		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("opening channel failed: {}", reply_message(reply)));
		}

		if (exchange_mode.empty())
		{
			auto declare_queue = declare_work_queue(conn, target_channel_id, routing_key);
			if (!declare_queue)
			{
				return std::unexpected(declare_queue.error());
			}
		}
		else
		{
			bool passive = false;
			bool durable = true;
			bool auto_delete = false;
			bool internal = false;

			amqp_exchange_declare_ok_t* result
				= amqp_exchange_declare(conn, target_channel_id, amqp_cstring_bytes(exchange.c_str()), amqp_cstring_bytes(exchange_mode.c_str()), passive, durable,
										auto_delete, internal, amqp_empty_table);
			if (amqp_get_rpc_reply(conn).reply_type != AMQP_RESPONSE_NORMAL)
			{
				return std::unexpected("declare exchange failed");
			}
		}

		if (use_confirm_select)
		{
			amqp_confirm_select(conn, target_channel_id);
			auto confirm_reply = amqp_get_rpc_reply(conn);
			if (confirm_reply.reply_type != AMQP_RESPONSE_NORMAL)
			{
				return std::unexpected(std::format("confirm select failed: {}", reply_message(confirm_reply)));
			}
		}

		amqp_bytes_t message_bytes{ message.size(), const_cast<char*>(message.data()) };
		amqp_basic_properties_t props{};
		props._flags = AMQP_BASIC_CONTENT_TYPE_FLAG | AMQP_BASIC_DELIVERY_MODE_FLAG;
		props.content_type = amqp_cstring_bytes(content_type.c_str());
		props.delivery_mode = static_cast<uint8_t>(delivery_mode);

		std::string expiration_str;
		if (expiration_millisecond.has_value())
		{
			expiration_str = std::to_string(expiration_millisecond.value());
			props._flags |= AMQP_BASIC_EXPIRATION_FLAG;
			props.expiration = amqp_cstring_bytes(expiration_str.c_str());
		}

		auto status = amqp_basic_publish(conn, target_channel_id, amqp_cstring_bytes(exchange.c_str()), amqp_cstring_bytes(routing_key.c_str()), use_confirm_select, 0,
										 &props, message_bytes);
		if (status != AMQP_STATUS_OK)
		{
			return std::unexpected(std::format("failed to send message: {}", status_message(static_cast<amqp_status_enum_>(status))));
		}

		if (use_confirm_select)
		{
			// Each publish owns a fresh channel with a single outstanding delivery.
			amqp_frame_t frame{};
			status = amqp_simple_wait_frame_noblock(conn, &frame, &operation_timeout);
			if (status != AMQP_STATUS_OK)
			{
				return std::unexpected(std::format("publisher confirmation failed: {}", status_message(static_cast<amqp_status_enum_>(status))));
			}
			if (frame.frame_type != AMQP_FRAME_METHOD || frame.channel != target_channel_id || frame.payload.method.id != AMQP_BASIC_ACK_METHOD)
			{
				return std::unexpected("broker did not acknowledge the published message");
			}
		}

		Logger::handle().write(LogTypes::Sequence, std::format("published message: routing_key[{}] => {} bytes", routing_key, message.length()));

		reply = amqp_channel_close(conn, target_channel_id, AMQP_REPLY_SUCCESS);
		if (reply.reply_type == AMQP_RESPONSE_NORMAL)
		{
			reply = amqp_connection_close(conn, AMQP_REPLY_SUCCESS);
		}
		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			auto error = std::format("publisher close failed: {}", reply_message(reply));
			if (!use_confirm_select)
			{
				return std::unexpected(error);
			}
			// An acknowledged delivery must not be retried on a later teardown failure.
			Logger::handle().write(LogTypes::Warning, error);
		}
		return {};
	}

	auto RabbitMQBase::basic_register_consume(int target_channel_id,
											  const std::string& target_queue_name,
											  const std::function<std::expected<void, std::string>(const std::string&, const std::string&, const std::string&)>& callback)
		-> std::expected<void, std::string>
	{
		if (!conn_)
		{
			return std::unexpected("connection is not established");
		}

		if (target_queue_name.contains('\0'))
		{
			return std::unexpected("invalid queue name");
		}

		auto added = consume_information_container_->add_consume_information(ConsumeInformation(target_channel_id, target_queue_name, callback));
		if (!added)
		{
			return std::unexpected(added.error());
		}

		auto registered = register_consumer(target_channel_id, target_queue_name);
		if (!registered)
		{
			consume_information_container_->remove_consume_information(target_queue_name);
			return std::unexpected(registered.error());
		}

		auto tag_stored = consume_information_container_->set_consumer_tag(target_queue_name, registered.value());
		if (!tag_stored)
		{
			unregister_consumer(target_channel_id, registered.value());
			consume_information_container_->remove_consume_information(target_queue_name);
			return std::unexpected(tag_stored.error());
		}

		return {};
	}

	auto RabbitMQBase::basic_unregister_consume(int target_channel_id, const std::string& target_queue) -> std::expected<void, std::string>
	{
		if (!conn_)
		{
			return std::unexpected("connection is not established");
		}

		auto removed_information = consume_information_container_->remove_consume_information(target_queue);
		if (!removed_information)
		{
			return std::unexpected(removed_information.error());
		}

		auto consume_information = removed_information.value();

		auto unregistered = unregister_consumer(consume_information.get_channel_id(), consume_information.get_consumer_tag());
		if (!unregistered)
		{
			consume_information_container_->add_consume_information(consume_information);
			return std::unexpected(unregistered.error());
		}
		return {};
	}

	auto RabbitMQBase::basic_connect(int heartbeat) -> std::expected<void, std::string>
	{
		basic_disconnect();

		ConnectionGuard connection(amqp_new_connection());
		std::string socket_type;
		auto created_socket = create_socket(connection.get(), socket_type);
		if (!created_socket)
		{
			return std::unexpected(created_socket.error());
		}

		conn_ = connection.get();
		auto result = basic_login(created_socket.value(), socket_type, heartbeat);
		if (!result)
		{
			conn_ = nullptr;
			return std::unexpected(result.error());
		}

		connection.release();
		consume_information_container_ = std::make_unique<ConsumeInformationContainer>(heartbeat);
		return {};
	}
	auto RabbitMQBase::basic_disconnect() -> std::expected<void, std::string>
	{
		// A failed reconnect retains the subscriptions even when there is no live connection.
		consume_information_container_.reset();
		if (conn_ == nullptr)
		{
			return {};
		}

		std::optional<std::string> close_error;

		if (amqp_get_sockfd(conn_) >= 0)
		{
			const auto reply = amqp_connection_close(conn_, AMQP_REPLY_SUCCESS);
			if (reply.reply_type != AMQP_RESPONSE_NORMAL)
			{
				close_error = std::format("closing connection failed: {}", reply_message(reply));
			}
		}

		int status = amqp_destroy_connection(conn_);
		if (status != AMQP_STATUS_OK && !close_error.has_value())
		{
			close_error = std::format("destroying connection failed: {}", status_message(static_cast<amqp_status_enum_>(status)));
		}

		conn_ = nullptr;

		if (close_error.has_value())
		{
			return std::unexpected(close_error.value());
		}

		return {};
	}
	auto RabbitMQBase::basic_start_consume() -> std::expected<void, std::string>
	{
		if (conn_ == nullptr)
		{
			return std::unexpected("cannot start to consuming_start: connection is not established");
		}

		if (thread_pool_ == nullptr)
		{
			return std::unexpected("cannot start to consuming_start: thread pool is not created");
		}

		if (continue_receiving_.exchange(true))
		{
			return std::unexpected("message receiving is already in progress");
		}

		auto added = thread_pool_->add_worker(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::LongTerm }));
		if (!added)
		{
			stop_receiving();
			return added;
		}

		auto result = thread_pool_->push(std::make_shared<Job>(JobPriorities::LongTerm, [this] { return consume_messages(); }, "consume_messages", false));
		if (!result)
		{
			stop_receiving();
			thread_pool_->remove_workers(JobPriorities::LongTerm);
		}
		return result;
	}

	auto RabbitMQBase::consume_messages(void) -> std::expected<void, std::string>
	{
		bool reconnection = false;

		while (continue_receiving_.load())
		{
			if (reconnection)
			{
				auto connected = reconnect();
				if (!connected)
				{
					Logger::handle().write(LogTypes::Error, std::format("cannot reconnect to consume message: {}", connected.error()));
					std::unique_lock lock(mutex_);
					retry_condition_.wait_for(lock, std::chrono::milliseconds(250), [this] { return !continue_receiving_.load(); });
					continue;
				}

				reconnection = false;
			}

			amqp_envelope_t envelope{};
			const timeval timeout{ 1, 0 };
			amqp_maybe_release_buffers(conn_);
			auto res = amqp_consume_message(conn_, &envelope, &timeout, 0);
			if (res.reply_type != AMQP_RESPONSE_NORMAL)
			{
				if (res.reply_type != AMQP_RESPONSE_LIBRARY_EXCEPTION || res.library_error != AMQP_STATUS_TIMEOUT)
				{
					Logger::handle().write(LogTypes::Sequence, std::format("attempt to reconnect due to: {}", reply_message(res)));
					reconnection = true;
				}
				continue;
			}

			std::unique_ptr<amqp_envelope_t, decltype(&amqp_destroy_envelope)> guard(&envelope, amqp_destroy_envelope);
			bool accepted = false;
			try
			{
				const auto routing_key = to_string(envelope.routing_key);
				const auto callback = consume_information_container_->get_consume_callback(routing_key);
				if (callback)
				{
					const auto& props = envelope.message.properties;
					const auto content_type = (props._flags & AMQP_BASIC_CONTENT_TYPE_FLAG) ? to_string(props.content_type) : std::string{};
					auto result = (*callback)(routing_key, to_string(envelope.message.body), content_type);
					accepted = result.has_value();
					if (!result)
					{
						Logger::handle().write(LogTypes::Error, std::format("message consume error: {}", result.error()));
					}
				}
				else
				{
					Logger::handle().write(LogTypes::Warning, "message consume error: routing key not found");
				}
			}
			catch (const std::exception& e)
			{
				Logger::handle().write(LogTypes::Exception, std::format("message consume exception: {}", e.what()));
				reconnection = true;
			}
			catch (...)
			{
				Logger::handle().write(LogTypes::Exception, "message consume exception: unexpected error");
				reconnection = true;
			}

			std::lock_guard lock(mutex_);
			const auto status
				= accepted ? amqp_basic_ack(conn_, envelope.channel, envelope.delivery_tag, 0) : amqp_basic_nack(conn_, envelope.channel, envelope.delivery_tag, 0, 1);
			if (status != AMQP_STATUS_OK)
			{
				reconnection = true;
			}
		}

		return {};
	}

	auto RabbitMQBase::basic_stop_consume() -> std::expected<void, std::string>
	{
		stop_receiving();

		if (!thread_pool_)
		{
			return std::unexpected("cannot stop consuming: thread pool is not created");
		}
		// A reconnect can leave the broker handle empty even after a successful worker shutdown.
		auto removed = thread_pool_->remove_workers(JobPriorities::LongTerm);
		if (!removed && !conn_)
		{
			return std::unexpected("cannot stop consuming: connection is not established");
		}
		return {};
	}

#if RABBITMQ_SSL_AVAILABLE
	auto RabbitMQBase::basic_ssl_setup(amqp_socket_t* socket) -> std::expected<void, std::string>
	{
		amqp_ssl_socket_set_verify_peer(socket, ssl_options_.verify_peer() ? 1 : 0);
		amqp_ssl_socket_set_verify_hostname(socket, ssl_options_.verify_hostname() ? 1 : 0);

		int status = AMQP_STATUS_OK;
		if (!ssl_options_.ca_cert().empty())
		{
			status = amqp_ssl_socket_set_cacert(socket, ssl_options_.ca_cert().c_str());
			if (status != AMQP_STATUS_OK)
			{
				return std::unexpected(std::format("setting CA certificate failed: {}", status_message(static_cast<amqp_status_enum_>(status))));
			}

			if (!ssl_options_.engine().empty())
			{
				status = amqp_set_ssl_engine(ssl_options_.engine().c_str());
				if (status != AMQP_STATUS_OK)
				{
					return std::unexpected(std::format("setting SSL engine failed: {}", status_message(static_cast<amqp_status_enum_>(status))));
				}
			}
		}

		if (!ssl_options_.client_cert().empty() && !ssl_options_.client_key().empty())
		{
			status = amqp_ssl_socket_set_key(socket, ssl_options_.client_cert().c_str(), ssl_options_.client_key().c_str());
			if (status != AMQP_STATUS_OK)
			{
				return std::unexpected(std::format("setting client certificate and key failed: {}", status_message(static_cast<amqp_status_enum_>(status))));
			}
		}

		return {};
	}
#else
	auto RabbitMQBase::basic_ssl_setup(amqp_socket_t* /*socket*/) -> std::expected<void, std::string>
	{
		return std::unexpected("SSL/TLS support is not available in rabbitmq-c for this build");
	}
#endif

	auto RabbitMQBase::basic_login(amqp_socket_t* socket, const std::string& socket_type, int heartbeat) -> std::expected<void, std::string>
	{
		return login(conn_, socket, socket_type, heartbeat);
	}

	auto RabbitMQBase::login(amqp_connection_state_t conn, amqp_socket_t* socket, const std::string& socket_type, int heartbeat) -> std::expected<void, std::string>
	{
		if (amqp_set_handshake_timeout(conn, &operation_timeout) != AMQP_STATUS_OK || amqp_set_rpc_timeout(conn, &operation_timeout) != AMQP_STATUS_OK)
		{
			return std::unexpected("cannot set AMQP operation timeouts");
		}
		const int status = amqp_socket_open_noblock(socket, host_.c_str(), port_, &operation_timeout);
		if (status != AMQP_STATUS_OK)
		{
			return std::unexpected(std::format("opening {} socket failed: {}", socket_type, status_message(static_cast<amqp_status_enum_>(status))));
		}

		auto reply = amqp_login(conn, "/", AMQP_DEFAULT_MAX_CHANNELS, AMQP_DEFAULT_FRAME_SIZE, heartbeat, AMQP_SASL_METHOD_PLAIN, user_name_.c_str(), password_.c_str());
		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("logging in failed: {}", reply_message(reply)));
		}

		return {};
	}

	auto RabbitMQBase::basic_start(amqp_socket_t* socket, const std::string& socket_type) -> std::expected<void, std::string>
	{
		auto logged_in = basic_login(socket, socket_type);
		if (!logged_in)
		{
			return std::unexpected(logged_in.error());
		}

		return start_thread_pool();
	}

	auto RabbitMQBase::basic_channel_open(int channel_id) -> std::expected<void, std::string>
	{
		if (conn_ == nullptr)
		{
			return std::unexpected("connection is not established");
		}

		amqp_channel_open(conn_, channel_id);

		auto reply = amqp_get_rpc_reply(conn_);
		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("opening channel failed: {}", reply_message(reply)));
		}

		return {};
	}

	auto RabbitMQBase::basic_channel_close(int channel_id) -> std::expected<void, std::string>
	{
		if (conn_ == nullptr)
		{
			return std::unexpected("connection is not established");
		}

		const auto reply = amqp_channel_close(conn_, channel_id, AMQP_REPLY_SUCCESS);
		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("closing channel failed: {}", reply_message(reply)));
		}

		return {};
	}

	auto RabbitMQBase::declare_work_queue(amqp_connection_state_t conn, int channel_id, const std::string& queue_name) -> std::expected<std::string, std::string>
	{
		return basic_declare_queue(conn, channel_id, queue_name, false, true, false, false);
	}

	auto RabbitMQBase::basic_declare_queue(
		amqp_connection_state_t conn, int target_channel_id, const std::string& queue_name, bool passive, bool durable, bool exclusive, bool auto_delete)
		-> std::expected<std::string, std::string>
	{
		std::unique_lock<std::mutex> unique(mutex_);
		amqp_queue_declare_ok_t* declare_result
			= amqp_queue_declare(conn, target_channel_id, amqp_cstring_bytes(queue_name.c_str()), passive, durable, exclusive, auto_delete, amqp_empty_table);
		auto declare_reply = amqp_get_rpc_reply(conn);
		unique.unlock();

		if (declare_reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("queue declaration failed: {}", reply_message(declare_reply)));
		}

		return std::string((char*)declare_result->queue.bytes, declare_result->queue.len);
	}

	auto RabbitMQBase::basic_delete_queue(amqp_connection_state_t conn, int target_channel_id, const std::string& queue_name, bool if_unused, bool if_empty)
		-> std::expected<void, std::string>
	{
		std::unique_lock<std::mutex> unique(mutex_);
		amqp_queue_delete_ok_t* result = amqp_queue_delete(conn, target_channel_id, amqp_cstring_bytes(queue_name.c_str()), if_unused, if_empty);
		auto reply = amqp_get_rpc_reply(conn);
		unique.unlock();

		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("deleting queue failed: {}", reply_message(reply)));
		}

		return {};
	}

	auto RabbitMQBase::basic_bind_queue(amqp_connection_state_t conn,
										int target_channel_id,
										const std::string& queue_name,
										const std::string& exchange,
										const std::string& routing_key) -> std::expected<void, std::string>
	{
		std::unique_lock<std::mutex> unique(mutex_);
		amqp_queue_bind_ok_t* result = amqp_queue_bind(conn, target_channel_id, amqp_cstring_bytes(queue_name.c_str()), amqp_cstring_bytes(exchange.c_str()),
													   amqp_cstring_bytes(routing_key.c_str()), amqp_empty_table);
		auto reply = amqp_get_rpc_reply(conn);
		unique.unlock();

		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("binding queue failed: {}", reply_message(reply)));
		}

		return {};
	}

	auto RabbitMQBase::create_socket(amqp_connection_state_t conn, std::string& socket_type) -> std::expected<amqp_socket_t*, std::string>
	{
		if (conn == nullptr)
		{
			return std::unexpected("cannot create AMQP connection");
		}
		amqp_socket_t* socket = nullptr;
		if (!ssl_options_.use_ssl())
		{
			try
			{
				socket = amqp_tcp_socket_new(conn);
			}
			catch (const std::exception& e)
			{
				return std::unexpected(std::format("creating TCP socket failed: {}", e.what()));
			}

			if (!socket)
			{
				return std::unexpected("creating TCP socket failed");
			}

			socket_type = "TCP";

			return socket;
		}
#if RABBITMQ_SSL_AVAILABLE
		try
		{
			socket = amqp_ssl_socket_new(conn);
		}
		catch (const std::exception& e)
		{
			return std::unexpected(std::format("creating SSL/TLS socket failed: {}", e.what()));
		}

		if (!socket)
		{
			return std::unexpected("creating SSL/TLS socket failed");
		}

		try
		{
			auto ssl_setup = basic_ssl_setup(socket);

			if (!ssl_setup)
			{
				return std::unexpected(ssl_setup.error());
			}
		}
		catch (const std::exception& e)
		{
			return std::unexpected(std::format("SSL/TLS setup failed: {}", e.what()));
		}

		socket_type = "SSL/TLS";

		return socket;
#else
		return std::unexpected("SSL/TLS requested, but rabbitmq-c in this build lacks SSL support");
#endif
	}

	auto RabbitMQBase::create_thread_pool() -> std::expected<void, std::string>
	{
		auto destroyed = destroy_thread_pool();
		if (!destroyed)
		{
			return std::unexpected(destroyed.error());
		}

		try
		{
			thread_pool_ = std::make_shared<ThreadPool>();
		}
		catch (const std::bad_alloc& e)
		{
			return std::unexpected(std::format("thread pool creation failed: {}", e.what()));
		}

		thread_pool_->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::Normal }));

		return {};
	}

	auto RabbitMQBase::destroy_thread_pool() -> std::expected<void, std::string>
	{
		if (thread_pool_ == nullptr)
		{
			return {};
		}

		thread_pool_->stop();

		thread_pool_.reset();

		return {};
	}

	auto RabbitMQBase::status_message(const amqp_status_enum_& status) -> std::string
	{
		std::string result = "";

		switch (status)
		{
		case AMQP_STATUS_OK:
			result = "Operation successful";
			break;
		case AMQP_STATUS_NO_MEMORY:
			result = "Memory allocation failed";
			break;
		case AMQP_STATUS_BAD_AMQP_DATA:
			result = "Incorrect or corrupt data received from the broker";
			break;
		case AMQP_STATUS_UNKNOWN_CLASS:
			result = "Unknown AMQP class received";
			break;
		case AMQP_STATUS_UNKNOWN_METHOD:
			result = "Unknown AMQP method received";
			break;
		case AMQP_STATUS_HOSTNAME_RESOLUTION_FAILED:
			result = "Unable to resolve the hostname";
			break;
		case AMQP_STATUS_INCOMPATIBLE_AMQP_VERSION:
			result = "Incompatible AMQP version advertised by broker";
			break;
		case AMQP_STATUS_CONNECTION_CLOSED:
			result = "Connection to the broker has been closed";
			break;
		case AMQP_STATUS_BAD_URL:
			result = "Malformed AMQP URL";
			break;
		case AMQP_STATUS_SOCKET_ERROR:
			result = "Socket error occurred";
			break;
		case AMQP_STATUS_INVALID_PARAMETER:
			result = "Invalid parameter passed into the function";
			break;
		case AMQP_STATUS_TABLE_TOO_BIG:
			result = "amqp_table_t object cannot be serialized due to small output buffer";
			break;
		case AMQP_STATUS_WRONG_METHOD:
			result = "Wrong method received";
			break;
		case AMQP_STATUS_TIMEOUT:
			result = "Operation timed out";
			break;
		case AMQP_STATUS_TIMER_FAILURE:
			result = "Underlying system timer facility failed";
			break;
		case AMQP_STATUS_HEARTBEAT_TIMEOUT:
			result = "Timed out waiting for heartbeat";
			break;
		case AMQP_STATUS_UNEXPECTED_STATE:
			result = "Unexpected protocol state";
			break;
		case AMQP_STATUS_SOCKET_CLOSED:
			result = "Underlying socket is closed";
			break;
		case AMQP_STATUS_SOCKET_INUSE:
			result = "Underlying socket is already open";
			break;
		case AMQP_STATUS_BROKER_UNSUPPORTED_SASL_METHOD:
			result = "Broker does not support the requested SASL mechanism";
			break;
		case AMQP_STATUS_UNSUPPORTED:
			result = "Parameter is unsupported in this version";
			break;
		case AMQP_STATUS_TCP_ERROR:
			result = "Generic TCP error occurred";
			break;
		case AMQP_STATUS_TCP_SOCKETLIB_INIT_ERROR:
			result = "Error initializing the socket library";
			break;
		case AMQP_STATUS_SSL_ERROR:
			result = "Generic SSL error occurred";
			break;
		case AMQP_STATUS_SSL_HOSTNAME_VERIFY_FAILED:
			result = "SSL validation of hostname against peer certificate failed";
			break;
		case AMQP_STATUS_SSL_PEER_VERIFY_FAILED:
			result = "SSL validation of peer certificate failed";
			break;
		case AMQP_STATUS_SSL_CONNECTION_FAILED:
			result = "SSL handshake failed";
			break;
		case AMQP_STATUS_SSL_SET_ENGINE_FAILED:
			result = "SSL setting engine failed";
			break;
		case AMQP_STATUS_SSL_UNIMPLEMENTED:
			result = "SSL API is not implemented";
			break;
		default:
			result = std::format("Unknown status: {}", static_cast<int>(status));
			break;
		}

		return result;
	}

	auto RabbitMQBase::reply_message(const amqp_rpc_reply_t& reply) -> std::string
	{
		std::string result = "";

		switch (reply.reply_type)
		{
		case AMQP_RESPONSE_NORMAL:
			result = "response normal, the RPC completed successfully";
			break;
		case AMQP_RESPONSE_NONE:
			result = "the library got an EOF from the socket";
			break;
		case AMQP_RESPONSE_LIBRARY_EXCEPTION:
			result = std::format("library exception: {}", status_message(static_cast<amqp_status_enum_>(reply.library_error)));
			break;
		case AMQP_RESPONSE_SERVER_EXCEPTION:
		{
			switch (reply.reply.id)
			{
			case AMQP_CONNECTION_CLOSE_METHOD:
			{
				amqp_channel_close_t* m = (amqp_channel_close_t*)reply.reply.decoded;
				result = std::format("server connection error {}h, message: {}", m->reply_code, std::string((char*)m->reply_text.bytes, m->reply_text.len));
				break;
			}
			case AMQP_CHANNEL_CLOSE_METHOD:
			{
				amqp_channel_close_t* m = (amqp_channel_close_t*)reply.reply.decoded;
				result = std::format("server channel error {}h, message: {}", m->reply_code, std::string((char*)m->reply_text.bytes, m->reply_text.len));
				break;
			}
			default:
				result = std::format("unknown server error, method id 0x{:08X}", reply.reply.id);
				break;
			}
		}
		break;
		}

		return result;
	}

	auto RabbitMQBase::register_consumer(int target_channel_id, const std::string& target_queue) -> std::expected<std::string, std::string>
	{
		std::unique_lock<std::mutex> unique(mutex_);
		amqp_basic_consume_ok_t* result
			= amqp_basic_consume(conn_, target_channel_id, amqp_cstring_bytes(target_queue.c_str()), amqp_empty_bytes, 0, 0, 0, amqp_empty_table);
		auto reply = amqp_get_rpc_reply(conn_);

		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("consuming_start failed: {}", reply_message(reply)));
		}

		std::string consumer_tag((char*)result->consumer_tag.bytes, result->consumer_tag.len);
		unique.unlock();

		return consumer_tag;
	}

	auto RabbitMQBase::unregister_consumer(int target_channel_id, const std::string& consumer_tag) -> std::expected<void, std::string>
	{
		std::unique_lock<std::mutex> unique(mutex_);
		amqp_basic_cancel_ok_t* result = amqp_basic_cancel(conn_, target_channel_id, amqp_cstring_bytes(consumer_tag.c_str()));
		auto reply = amqp_get_rpc_reply(conn_);
		unique.unlock();

		if (reply.reply_type != AMQP_RESPONSE_NORMAL)
		{
			return std::unexpected(std::format("consuming_stop failed: {}", reply_message(reply)));
		}

		return {};
	}

	auto RabbitMQBase::reconnect(void) -> std::expected<void, std::string>
	{
		if (consume_information_container_ == nullptr)
		{
			return std::unexpected("cannot reconnect: consume information container is not created");
		}

		auto previous = std::move(consume_information_container_);
		auto restore = [&](const std::string& error) -> std::expected<void, std::string>
		{
			consume_information_container_ = std::move(previous);
			return std::unexpected(error);
		};

		auto connected = basic_connect(previous->get_heartbeat());
		if (!connected)
		{
			return restore(connected.error());
		}

		std::set<int> opened_channels;
		for (const auto& information : previous->get_consume_informations())
		{
			const auto channel_id = information.get_channel_id();
			if (opened_channels.insert(channel_id).second)
			{
				auto opened = basic_channel_open(channel_id);
				if (!opened)
				{
					return restore(opened.error());
				}

				auto declared = redeclare_channel();
				if (!declared)
				{
					return restore(declared.error());
				}
			}

			auto registered = basic_register_consume(channel_id, information.get_queue_name(), information.get_callback());
			if (!registered)
			{
				return restore(registered.error());
			}
		}

		return {};
	}

}
