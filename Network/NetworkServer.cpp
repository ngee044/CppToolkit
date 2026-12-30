#include "NetworkServer.h"

#include "Job.h"
#include "Logger.h"
#include "Converter.h"
#include "ThreadWorker.h"
#include "NetworkSession.h"

#include <format>

#include "boost/json.hpp"

#include <functional>
#include <chrono>
#include <expected>

using namespace Thread;
using namespace Utilities;

namespace Network
{
	NetworkServer::NetworkServer(const std::string& id, uint16_t high_priority_count, uint16_t normal_priority_count, uint16_t low_priority_count)
		: id_(id)
		, buffer_size_(1024)
		, high_priority_count_(high_priority_count)
		, normal_priority_count_(normal_priority_count)
		, low_priority_count_(low_priority_count)
		, heartbeat_enabled_(false)
		, heartbeat_interval_sec_(30)
#ifdef USE_ENCRYPT_MODULE
		, encrypt_mode_(false)
#endif
		, maintenance_interval_sec_(5)
		, heartbeat_missed_tolerance_(3)
	{
	}

	NetworkServer::~NetworkServer(void)
	{
		destroy_io_context();

		Logger::handle().write(LogTypes::Sequence, std::format("destroyed NetworkServer on {}", id()));
	}

	auto NetworkServer::get_ptr(void) -> std::shared_ptr<NetworkServer> { return shared_from_this(); }

	auto NetworkServer::id(const std::string& new_id) -> void { id_ = new_id; }

	auto NetworkServer::id(void) const -> std::string { return id_; }

#ifdef USE_ENCRYPT_MODULE
	auto NetworkServer::encrypt_mode(bool mode) -> void { encrypt_mode_ = mode; }

	auto NetworkServer::encrypt_mode(void) -> const bool { return encrypt_mode_; }
#endif

	auto NetworkServer::register_key(const std::string& key) -> void { registered_key_ = key; }

	auto NetworkServer::heartbeat_mode(bool enable, uint32_t interval_sec) -> void
	{
		heartbeat_enabled_ = enable;
		heartbeat_interval_sec_ = interval_sec == 0 ? 1 : interval_sec;
	}

	auto NetworkServer::heartbeat_tolerance(uint32_t missed_count) -> void
	{
		// Minimum of 1 to avoid immediate expiration
		heartbeat_missed_tolerance_ = missed_count == 0 ? 1 : missed_count;
	}

	auto NetworkServer::maintenance_interval(uint32_t interval_sec) -> void
	{
		// Minimum of 1 second
		maintenance_interval_sec_ = interval_sec == 0 ? 1 : interval_sec;
	}

	auto NetworkServer::start(uint16_t port, size_t socket_buffer_size) -> std::expected<void, std::string>
	{
		stop();

		{
			std::scoped_lock lock(mutex_);
			if (io_context_)
			{
				return std::unexpected("previous server shutdown is still in progress");
			}

			buffer_size_ = socket_buffer_size;
			auto result = create_io_context(port);
			if (!result)
			{
				return result;
			}

			wait_connection();
			if (auto started = create_thread_pool(); !started)
			{
				acceptor_.reset();
				io_context_.reset();
				return started;
			}
		}
		start_maintenance_job();

		return {};
	}

	auto NetworkServer::send_binary(const std::vector<uint8_t>& binary, const std::string& message, const std::string& id, const std::string& sub_id)
		-> std::expected<void, std::string>
	{
		return send_to_sessions(id, sub_id, [&](NetworkSession& session) { return session.send_binary(binary, message); });
	}

	auto NetworkServer::send_message(const std::string& message, const std::string& id, const std::string& sub_id) -> std::expected<void, std::string>
	{
		return send_to_sessions(id, sub_id, [&](NetworkSession& session) { return session.send_message(message); });
	}

	auto NetworkServer::send_files(const std::vector<std::pair<std::string, std::string>>& file_informations, const std::string& id, const std::string& sub_id)
		-> std::expected<void, std::string>
	{
		return send_to_sessions(id, sub_id, [&](NetworkSession& session) { return session.send_files(file_informations); });
	}

	auto NetworkServer::send_to_sessions(const std::string& id, const std::string& sub_id, const std::function<std::expected<void, std::string>(NetworkSession&)>& send)
		-> std::expected<void, std::string>
	{
		if (id.empty() && !sub_id.empty())
		{
			return std::unexpected("a session sub-ID requires a client ID");
		}
		std::vector<std::shared_ptr<NetworkSession>> snapshot;
		{
			std::scoped_lock lock(mutex_);
			snapshot = sessions_;
		}

		bool matched = false;
		std::string broadcast_error;
		for (const auto& session : snapshot)
		{
			if (!session || (!id.empty() && (session->id() != id || (!sub_id.empty() && session->sub_id() != sub_id))))
			{
				continue;
			}
			matched = true;
			auto result = send(*session);
			if (result)
			{
				continue;
			}
			if (!id.empty())
			{
				return result;
			}
			if (!broadcast_error.empty())
			{
				broadcast_error += "; ";
			}
			broadcast_error += result.error();
		}
		if (!id.empty() && !matched)
		{
			return std::unexpected("no matching client session");
		}
		if (!broadcast_error.empty())
		{
			return std::unexpected(broadcast_error);
		}
		return {};
	}

	auto NetworkServer::wait_stop(uint32_t seconds) -> std::expected<void, std::string>
	{
		std::unique_lock lock(mutex_);
		if (!io_context_)
		{
			return std::unexpected("io_context is null");
		}
		if (waiting_for_stop_ || tearing_down_)
		{
			return std::unexpected("server is already waiting for stop or shutting down");
		}
		waiting_for_stop_ = true;
		if (seconds == 0)
		{
			stop_condition_.wait(lock, [this] { return tearing_down_; });
		}
		else
		{
			stop_condition_.wait_for(lock, std::chrono::seconds(seconds), [this] { return tearing_down_; });
		}
		tearing_down_ = true;
		waiting_for_stop_ = false;
		lock.unlock();
		destroy_io_context();
		return {};
	}

	auto NetworkServer::stop(void) -> std::expected<void, std::string>
	{
		{
			std::scoped_lock lock(mutex_);
			if (!io_context_)
			{
				return std::unexpected("io_context is null");
			}
			if (tearing_down_)
			{
				return {};
			}
			tearing_down_ = true;
			if (waiting_for_stop_)
			{
				stop_condition_.notify_one();
				return {};
			}
		}
		destroy_io_context();
		return {};
	}

	auto NetworkServer::received_connection_callback(const std::function<std::expected<void, std::string>(const std::string&, const std::string&, bool)>& callback)
		-> void
	{
		received_connection_callback_ = callback;
	}

	auto NetworkServer::received_binary_callback(
		const std::function<std::expected<void, std::string>(const std::string&, const std::string&, const std::string&, const std::vector<uint8_t>&)>& callback) -> void
	{
		received_binary_callback_ = callback;
	}

	auto NetworkServer::received_message_callback(
		const std::function<std::expected<void, std::string>(const std::string&, const std::string&, const std::string&)>& callback) -> void
	{
		received_message_callback_ = callback;
	}

	auto NetworkServer::received_file_callback(
		const std::function<std::expected<void, std::string>(const std::string&, const std::string&, const std::string&, const std::vector<uint8_t>&)>& callback) -> void
	{
		received_file_callback_ = callback;
	}

	auto NetworkServer::received_files_callback(
		const std::function<std::expected<void, std::string>(
			const std::string&, const std::string&, const std::vector<std::string>&, const std::vector<std::pair<std::string, std::string>>&)>& callback) -> void
	{
		received_files_callback_ = callback;
	}

	auto NetworkServer::drop_session(const std::string& id, const std::string& sub_id) -> void
	{
		remove_sessions([&](NetworkSession& session) { return session.id() == id && session.sub_id() == sub_id; });
	}

	auto NetworkServer::drop_sessions(const std::string& id) -> void
	{
		remove_sessions([&](NetworkSession& session) { return session.id() == id; });
	}

	auto NetworkServer::remove_sessions(const std::function<bool(NetworkSession&)>& match) -> size_t
	{
		std::vector<std::shared_ptr<NetworkSession>> removed;
		size_t remaining;
		{
			std::scoped_lock lock(mutex_);
			std::erase_if(sessions_,
						  [&](const auto& session)
						  {
							  if (session && !match(*session))
							  {
								  return false;
							  }
							  if (session)
							  {
								  removed.push_back(session);
							  }
							  return true;
						  });
			remaining = sessions_.size();
			if (removed.empty())
			{
				return remaining;
			}
			++pending_removals_;
		}

		// Session workers can call send_message() while stop() joins them.
		for (const auto& session : removed)
		{
			session->stop();
		}
		removed.clear();
		std::scoped_lock lock(mutex_);
		if (--pending_removals_ == 0)
		{
			stop_condition_.notify_all();
		}
		return remaining;
	}

	auto NetworkServer::received_connection(const std::vector<uint8_t>& condition) -> std::expected<void, std::string>
	{
		std::scoped_lock lock(mutex_);
		if (tearing_down_ || !thread_pool_)
		{
			return std::unexpected("there is no thread pool handle");
		}

		auto push_result = thread_pool_->push(std::make_shared<Job>(
			JobPriorities::Normal, condition, std::bind(&NetworkServer::received_connection_handler, this, std::placeholders::_1), "received_connection_job"));
		if (!push_result)
		{
			return std::unexpected(push_result.error());
		}
		return {};
	}

	auto NetworkServer::received_binary(const std::string& id, const std::string& sub_id, const std::string& message, const std::vector<uint8_t>& data)
		-> std::expected<void, std::string>
	{
		if (received_binary_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle received binary");
		}

		return received_binary_callback_(id, sub_id, message, data);
	}

	auto NetworkServer::received_message(const std::string& id, const std::string& sub_id, const std::string& message) -> std::expected<void, std::string>
	{
		if (received_message_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle received message");
		}

		return received_message_callback_(id, sub_id, message);
	}

	auto NetworkServer::received_file(const std::string& id, const std::string& sub_id, const std::string& message, const std::vector<uint8_t>& file_path)
		-> std::expected<void, std::string>
	{
		if (received_file_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle received file");
		}

		return received_file_callback_(id, sub_id, message, file_path);
	}

	auto NetworkServer::received_files(const std::string& id,
									   const std::string& sub_id,
									   const std::vector<std::string>& failures,
									   const std::vector<std::pair<std::string, std::string>>& successes) -> std::expected<void, std::string>
	{
		if (received_files_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle received files");
		}

		return received_files_callback_(id, sub_id, failures, successes);
	}

	auto NetworkServer::create_io_context(uint16_t port) -> std::expected<void, std::string>
	{
		try
		{
			auto context = std::make_shared<boost::asio::io_context>();
			acceptor_ = std::make_shared<boost::asio::ip::tcp::acceptor>(*context, boost::asio::ip::tcp::endpoint(boost::asio::ip::tcp::v4(), port));
			io_context_ = std::move(context);
		}
		catch (const std::exception& e)
		{
			auto message = std::format("cannot create acceptor on NetworkServer on {} => {}", id_, e.what());
			Logger::handle().write(LogTypes::Exception, message);
			return std::unexpected(message);
		}

		tearing_down_ = false;
		return {};
	}

	auto NetworkServer::start_maintenance_job(void) -> void
	{
		std::scoped_lock lock(mutex_);
		if (tearing_down_ || !io_context_)
		{
			return;
		}

		if (!maintenance_timer_)
		{
			maintenance_timer_ = std::make_shared<boost::asio::steady_timer>(*io_context_);
		}
		maintenance_timer_->expires_after(std::chrono::seconds(maintenance_interval_sec_));
		maintenance_timer_->async_wait(
			[this](const boost::system::error_code& ec)
			{
				if (ec)
				{
					return;
				}
				// A queued disconnect removes its own session. Reclaim failed notifications here.
				const auto remaining = remove_sessions(
					[](NetworkSession& session)
					{
						const auto state = session.state();
						return state == SessionState::Closing || state == SessionState::Closed;
					});
				Logger::handle().write(LogTypes::Information,
									   std::format("maintenance: sessions={} (heartbeat:{}s enabled:{})", remaining, heartbeat_interval_sec_, heartbeat_enabled_));
				start_maintenance_job();
			});
	}

	auto NetworkServer::stop_maintenance_job(void) -> void
	{
		if (maintenance_timer_)
		{
			maintenance_timer_->cancel();
			maintenance_timer_.reset();
		}
	}

	auto NetworkServer::destroy_io_context(void) -> void
	{
		{
			std::scoped_lock<std::mutex> lock(mutex_);

			tearing_down_ = true;

			stop_maintenance_job();

			if (thread_pool_ != nullptr)
			{
				thread_pool_->lock(true);
			}

			if (acceptor_ != nullptr)
			{
				boost::system::error_code ignored;
				acceptor_->cancel(ignored);
				acceptor_->close(ignored);
			}

			if (io_context_ != nullptr)
			{
				io_context_->stop();
			}
		}

		destroy_thread_pool();
		remove_sessions([](NetworkSession&) { return true; });

		// A concurrent drop may already have detached a session whose worker is still running.
		std::unique_lock lock(mutex_);
		stop_condition_.wait(lock, [this] { return pending_removals_ == 0; });

		acceptor_.reset();
		io_context_.reset();
	}

	auto NetworkServer::create_thread_pool(void) -> std::expected<void, std::string>
	{
		auto pool = std::make_shared<ThreadPool>(std::format("ThreadPool on NetworkServer on {}", id_));
		pool->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::Normal }));
		pool->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::LongTerm }));
		auto queued = pool->push(std::make_shared<Job>(JobPriorities::LongTerm, [this] { return run(); }, "run", false));
		if (!queued)
		{
			return queued;
		}
		if (auto started = pool->start(); !started)
		{
			return started;
		}
		thread_pool_ = std::move(pool);
		return {};
	}

	auto NetworkServer::destroy_thread_pool(void) -> void
	{
		if (thread_pool_ == nullptr)
		{
			return;
		}

		thread_pool_->stop(true);
		thread_pool_.reset();
	}

	auto NetworkServer::wait_connection(void) -> void
	{
		if (acceptor_ == nullptr)
		{
			return;
		}

		acceptor_->async_accept(
			[this](boost::system::error_code ec, boost::asio::ip::tcp::socket new_socket)
			{
				{
					std::scoped_lock lock(mutex_);
					if (tearing_down_ || ec == boost::asio::error::operation_aborted)
					{
						return;
					}
					wait_connection();
				}
				if (ec)
				{
					Logger::handle().write(LogTypes::Error, std::format("accept failed: {}", ec.message()));
					return;
				}

				std::shared_ptr<NetworkSession> session;
				try
				{
					session = std::make_shared<NetworkSession>(id_,
#ifdef USE_ENCRYPT_MODULE
															   encrypt_mode_,
#endif
															   high_priority_count_, normal_priority_count_, low_priority_count_, heartbeat_enabled_,
															   heartbeat_interval_sec_);
					session->register_key(registered_key_);
					// Apply heartbeat tolerance to the new session
					session->set_max_missed_heartbeats(heartbeat_missed_tolerance_);
					session->server_managed_ = true;
					session->received_connection_callback(std::bind(&NetworkServer::received_connection, this, std::placeholders::_1));
					session->received_binary_callback(
						std::bind(&NetworkServer::received_binary, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4));
					session->received_message_callback(
						std::bind(&NetworkServer::received_message, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
					session->received_file_callback(
						std::bind(&NetworkServer::received_file, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4));
					session->received_files_callback(
						std::bind(&NetworkServer::received_files, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4));

					std::scoped_lock lock(mutex_);
					if (tearing_down_)
					{
						return;
					}
					session->start(std::make_shared<boost::asio::ip::tcp::socket>(std::move(new_socket)), buffer_size_);
					if (session->state() != SessionState::Closed)
					{
						sessions_.push_back(std::move(session));
					}
				}
				catch (const std::exception& e)
				{
					if (session)
					{
						session->stop();
					}
					Logger::handle().write(LogTypes::Error, std::format("cannot start session: {}", e.what()));
				}
			});
	}

	auto NetworkServer::received_connection_handler(const std::vector<uint8_t>& condition) -> std::expected<void, std::string>
	{
		boost::json::object condition_message;
		try
		{
			condition_message = boost::json::parse(Converter::to_string(condition)).as_object();
		}
		catch (const std::exception& e)
		{
			Logger::handle().write(LogTypes::Error, std::format("invalid connection json: {}", e.what()));
			return std::unexpected("invalid connection json");
		}

		if (!condition_message.if_contains("id") || !condition_message.at("id").is_string())
		{
			return std::unexpected("invalid connection message: missing id");
		}

		if (!condition_message.if_contains("sub_id") || !condition_message.at("sub_id").is_string())
		{
			return std::unexpected("invalid connection message: missing sub_id");
		}

		if (!condition_message.if_contains("condition") || !condition_message.at("condition").is_bool())
		{
			return std::unexpected("invalid connection message: missing condition");
		}

		const std::string id(condition_message.at("id").as_string());
		const std::string sub_id(condition_message.at("sub_id").as_string());
		Logger::handle().write(LogTypes::Debug,
							   std::format("received connection message from NetworkSession : [{}:{}] => {}", id, sub_id, condition_message.at("condition").as_bool()));

		if (!condition_message.at("condition").as_bool())
		{
			remove_sessions([&](NetworkSession& session) { return session.sub_id() == sub_id && session.condition() == ConnectConditions::Expired; });
		}

		{
			std::scoped_lock lock(mutex_);
			Logger::handle().write(LogTypes::Information, std::format("working session count : {}", sessions_.size()));
			size_t create_cnt = 0, handshaking_cnt = 0, authed_cnt = 0, ingame_cnt = 0, closing_cnt = 0, closed_cnt = 0;
			for (const auto& s : sessions_)
			{
				if (!s)
				{
					continue;
				}
				switch (s->state())
				{
				case SessionState::Create:
					create_cnt++;
					break;
				case SessionState::Handshaking:
					handshaking_cnt++;
					break;
				case SessionState::Authenticated:
					authed_cnt++;
					break;
				case SessionState::InGame:
					ingame_cnt++;
					break;
				case SessionState::Closing:
					closing_cnt++;
					break;
				case SessionState::Closed:
					closed_cnt++;
					break;
				default:
					break;
				}
			}

			Logger::handle().write(LogTypes::Debug, std::format("sessions by state - Create:{} Handshaking:{} Authenticated:{} InGame:{} Closing:{} Closed:{}",
																create_cnt, handshaking_cnt, authed_cnt, ingame_cnt, closing_cnt, closed_cnt));
		}

		if (received_connection_callback_ == nullptr)
		{
			return std::unexpected("there is no callback to handle received connection");
		}

		return received_connection_callback_(id, sub_id, condition_message.at("condition").as_bool());
	}

	auto NetworkServer::run(void) -> std::expected<void, std::string>
	{
		Logger::handle().write(LogTypes::Debug, std::format("started io_context on NetworkServer for {}", id_));

		try
		{
			io_context_->run();
		}
		catch (const std::overflow_error& message)
		{
			return std::unexpected(std::format("stop io_context on NetworkServer for {} => {}", id_, message.what()));
		}
		catch (const std::runtime_error& message)
		{
			return std::unexpected(std::format("stop io_context on NetworkServer for {} => {}", id_, message.what()));
		}
		catch (const std::exception& message)
		{
			return std::unexpected(std::format("stop io_context on NetworkServer for {} => {}", id_, message.what()));
		}
		catch (...)
		{
			return std::unexpected(std::format("stop io_context on NetworkServer for {} => unexpected error", id_));
		}

		Logger::handle().write(LogTypes::Debug, std::format("stopped io_context on NetworkServer for {}", id_));

		return {};
	}
}
