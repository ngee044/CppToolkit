#include "DataHandler.h"

#include "Job.h"
#include "File.h"
#include "Logger.h"
#include "Combiner.h"
#include "Converter.h"
#include "Encryptor.h"
#include "Generator.h"
#include "Compressor.h"
#include "SendingJob.h"
#include "ReceivingJob.h"
#include "ThreadWorker.h"
#include "JobPool.h"
#include "FileSendingJob.h"
#include "FileManager.h"
#include "NetworkConstexpr.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <expected>

#include <filesystem>

using namespace Thread;
using namespace Utilities;

namespace Network
{
	namespace
	{
		constexpr uint16_t frame_block_bytes = 1024;
		constexpr size_t frame_header_bytes = 2 * sizeof(size_t) + sizeof(uint8_t);
	}

	DataHandler::DataHandler(uint16_t high_priority_count, uint16_t normal_priority_count, uint16_t low_priority_count)
		: buffer_size_(1024)
		, condition_(ConnectConditions::None)
		, high_priority_count_(high_priority_count)
		, normal_priority_count_(normal_priority_count)
		, low_priority_count_(std::max<uint16_t>(1, low_priority_count))
#ifdef USE_ENCRYPT_MODULE
		, encrypt_mode_(false)
#endif
		, receiving_buffers_(std::make_shared<uint8_t[]>(buffer_size_))
	{
		start_code((char)253, (char)253, (char)253, (char)253);
		end_code((char)252, (char)252, (char)252, (char)252);
	}

	DataHandler::~DataHandler(void) { Logger::handle().write(LogTypes::Sequence, std::format("destroyed NetworkClient on {}", id())); }

	auto DataHandler::id(const std::string& new_id) -> void
	{
		std::scoped_lock lock(mutex_);
		id_ = new_id;

		if (thread_pool_)
		{
			thread_pool_->thread_title(new_id);
		}
	}

	auto DataHandler::id(void) const -> std::string
	{
		std::scoped_lock lock(mutex_);
		return id_;
	}

	auto DataHandler::sub_id(void) const -> std::string
	{
		std::scoped_lock lock(mutex_);
		return sub_id_;
	}

	auto DataHandler::strand(void) -> std::shared_ptr<boost::asio::strand<boost::asio::any_io_executor>>
	{
		std::scoped_lock<std::mutex> lock(mutex_);
		return strand_;
	}

	auto DataHandler::set_self_guard(const std::weak_ptr<void>& self) -> void { self_guard_ = self; }

	auto DataHandler::alive(void) const -> bool { return !self_guard_.expired(); }

	auto DataHandler::start_code(char code1, char code2, char code3, char code4) -> void
	{
		start_code_tag_.clear();

		start_code_tag_.push_back(code1);
		start_code_tag_.push_back(code2);
		start_code_tag_.push_back(code3);
		start_code_tag_.push_back(code4);
	}

	auto DataHandler::end_code(char code1, char code2, char code3, char code4) -> void
	{
		end_code_tag_.clear();

		end_code_tag_.push_back(code1);
		end_code_tag_.push_back(code2);
		end_code_tag_.push_back(code3);
		end_code_tag_.push_back(code4);
	}

#ifdef USE_ENCRYPT_MODULE
	auto DataHandler::encrypt_mode(void) -> const bool
	{
		std::scoped_lock lock(mutex_);
		return encrypt_mode_;
	}
#endif

	auto DataHandler::send_binary(const std::vector<uint8_t>& binary, const std::string& message) -> std::expected<void, std::string>
	{
		auto pool = thread_pool();
		if (condition_ != ConnectConditions::Confirmed)
		{
			return std::unexpected(std::format("cannot send binary due to connect condition on {}: not confirmed", id()));
		}

		if (binary.size() > MAX_FRAME_SIZE || message.size() > MAX_FRAME_SIZE - binary.size())
		{
			return std::unexpected("binary payload exceeds the size limit");
		}

		std::vector<uint8_t> data;
		Combiner::append(data, Converter::to_array(message));
		Combiner::append(data, binary);

		return enqueue_frame(pool, DataModes::Binary, data);
	}

	auto DataHandler::send_message(const std::string& message) -> std::expected<void, std::string>
	{
		auto pool = thread_pool();
		if (condition_ != ConnectConditions::Confirmed)
		{
			return std::unexpected(std::format("cannot send message due to connect condition on {}: not confirmed", id()));
		}

		if (message.size() > MAX_FRAME_SIZE - frame_header_bytes)
		{
			return std::unexpected("message exceeds the size limit");
		}
		return enqueue_frame(pool, DataModes::Message, Converter::to_array(message));
	}

	auto DataHandler::send_files(const std::vector<std::pair<std::string, std::string>>& file_informations) -> std::expected<void, std::string>
	{
		auto pool = thread_pool();
		if (condition_ != ConnectConditions::Confirmed)
		{
			return std::unexpected(std::format("cannot send files due to connect condition on {}: not confirmed", id()));
		}

		if (!pool)
		{
			return std::unexpected("thread pool has no handle");
		}

		if (file_informations.empty())
		{
			return std::unexpected("file list is empty");
		}
		if (file_informations.size() >= MAX_PENDING_SEND_JOBS)
		{
			return std::unexpected("too many pending file send jobs");
		}

		const auto guid = Converter::to_array(Generator::guid());
		const auto count = file_informations.size();
		std::vector<uint8_t> number(sizeof(size_t));
		std::memcpy(number.data(), &count, sizeof(count));
		std::vector<uint8_t> start_code;
		Combiner::append(start_code, guid);
		Combiner::append(start_code, { static_cast<uint8_t>(FileModes::Start) });
		Combiner::append(start_code, number);

		std::vector<std::shared_ptr<Job>> files;
		files.reserve(count);
		for (size_t index = 0; index < count; ++index)
		{
			const auto& [file_path, message] = file_informations[index];
			if (file_path.contains('\0'))
			{
				return std::unexpected("file path contains an embedded NUL byte");
			}
			if (message.size() >= MAX_FRAME_SIZE)
			{
				return std::unexpected("file message exceeds the size limit");
			}
			std::memcpy(number.data(), &index, sizeof(index));
			const auto label = Converter::to_array(message);
			// Even a failed file must have a deliverable result before the receiver is told to expect it.
			auto failure = encode_frame(DataModes::File, FileSendingJob::make_packet(guid, number, label, nullptr));
			if (!failure)
			{
				return std::unexpected(failure.error());
			}
			std::vector<uint8_t> file_data;
			Combiner::append(file_data, guid);
			Combiner::append(file_data, number);
			Combiner::append(file_data, Converter::to_array(file_path));
			Combiner::append(file_data, label);
			files.push_back(std::make_shared<FileSendingJob>(file_data, std::bind(&DataHandler::send, this, std::placeholders::_1, std::placeholders::_2)));
		}
		return enqueue_frame(pool, DataModes::File, start_code, files);
	}

#ifdef USE_ENCRYPT_MODULE
	auto DataHandler::encrypt_mode(bool mode) -> void
	{
		std::scoped_lock lock(mutex_);
		encrypt_mode_ = mode;
	}

	auto DataHandler::key(const std::string& key_value) -> void
	{
		std::scoped_lock lock(mutex_);
		key_ = key_value;
	}

	auto DataHandler::key(void) -> const std::string
	{
		std::scoped_lock lock(mutex_);
		return key_;
	}

	auto DataHandler::iv(const std::string& iv_value) -> void
	{
		std::scoped_lock lock(mutex_);
		iv_ = iv_value;
	}

	auto DataHandler::iv(void) -> const std::string
	{
		std::scoped_lock lock(mutex_);
		return iv_;
	}
#endif

	auto DataHandler::save_temp_path(const std::vector<uint8_t> data) -> std::optional<std::string>
	{
		std::error_code error;
		auto temp_path = std::filesystem::temp_directory_path(error);
		if (error)
		{
			Logger::handle().write(LogTypes::Error, std::format("cannot locate temp directory: {}", error.message()));
			return std::nullopt;
		}

		temp_path.append(Generator::guid());

		std::string temp_file_path = temp_path.string();

		File temp_file;
		auto open_result = temp_file.open(temp_file_path, std::ios::out | std::ios::binary | std::ios::noreplace, std::locale());
		if (!open_result)
		{
			temp_file.close();

			Logger::handle().write(LogTypes::Error, std::format("cannot create temp file: {}", open_result.error()));

			return std::nullopt;
		}

		auto write_result = temp_file.write_bytes(data);
		if (!write_result)
		{
			temp_file.close();

			std::error_code ignored;
			std::filesystem::remove(temp_path, ignored);
			Logger::handle().write(LogTypes::Error, std::format("cannot write temp file: {}", write_result.error()));

			return std::nullopt;
		}

		temp_file.close();

		return temp_file_path;
	}

	auto DataHandler::handle_binary(const std::vector<uint8_t>& data,
									const std::function<std::expected<void, std::string>(const std::string&, const std::vector<uint8_t>&)>& callback)
		-> std::expected<void, std::string>
	{
		if (condition() != ConnectConditions::Confirmed)
		{
			condition(ConnectConditions::Expired);
			return std::unexpected("cannot handle binary before connection confirmation");
		}

		size_t offset = 0;
		auto message = Combiner::divide(data, offset);
		const auto body_offset = offset;
		auto binary = Combiner::divide(data, offset);
		if (body_offset == 0 || offset == body_offset || offset != data.size())
		{
			return std::unexpected("invalid binary message fields");
		}
		if (!callback)
		{
			return std::unexpected("there is no callback to handle binary data");
		}
		return callback(Converter::to_string(message), binary);
	}

	auto DataHandler::handle_file(const std::vector<uint8_t>& data,
								  FileManager& manager,
								  const std::function<void(const std::string&, const std::vector<uint8_t>&)>& callback) -> std::expected<void, std::string>
	{
		if (condition() != ConnectConditions::Confirmed)
		{
			condition(ConnectConditions::Expired);
			return std::unexpected("cannot handle file before connection confirmation");
		}

		size_t offset = 0;
		const auto guid = Converter::to_string(Combiner::divide(data, offset));
		const auto mode_bytes = Combiner::divide(data, offset);
		const auto index_bytes = Combiner::divide(data, offset);
		if (guid.empty() || mode_bytes.size() != 1 || index_bytes.size() != sizeof(size_t))
		{
			return std::unexpected("invalid file message header");
		}

		size_t index = 0;
		std::memcpy(&index, index_bytes.data(), sizeof(index));
		const auto mode = static_cast<FileModes>(mode_bytes.front());
		if (mode == FileModes::Start)
		{
			if (offset != data.size() || index == 0 || index >= MAX_PENDING_SEND_JOBS)
			{
				return std::unexpected("invalid file transfer start");
			}
			return manager.start(guid, index);
		}
		if (mode != FileModes::Success && mode != FileModes::Failure)
		{
			return std::unexpected("invalid file message mode");
		}

		const auto before_message = offset;
		const auto message = Converter::to_string(Combiner::divide(data, offset));
		if (offset == before_message)
		{
			return std::unexpected("missing file message");
		}
		std::vector<uint8_t> file_data;
		if (mode == FileModes::Success)
		{
			const auto before_body = offset;
			file_data = Combiner::divide(data, offset);
			if (offset == before_body)
			{
				return std::unexpected("missing file contents");
			}
		}
		if (offset != data.size() || !manager.claim_file(guid, index))
		{
			return std::unexpected("invalid file transfer or index");
		}
		if (mode == FileModes::Failure)
		{
			return manager.failure(guid, message);
		}
		auto pool = thread_pool();
		if (!pool)
		{
			return std::unexpected("thread pool has no handle");
		}
		return pool->push(std::make_shared<Job>(
			JobPriorities::High, file_data,
			[this, &manager, guid, message, callback](const std::vector<uint8_t>& contents) -> std::expected<void, std::string>
			{
				auto path = save_temp_path(contents);
				if (!path)
				{
					return manager.failure(guid, message);
				}
				try
				{
					callback(message, Converter::to_array(*path));
				}
				catch (...)
				{
					Logger::handle().write(LogTypes::Exception, "file callback failed");
				}
				return manager.success(guid, message, *path);
			},
			"received_file"));
	}

	auto DataHandler::sub_id(const std::string& new_id) -> void
	{
		std::scoped_lock lock(mutex_);
		sub_id_ = new_id;
	}

	auto DataHandler::create_thread_pool(const std::string& thread_pool_title) -> std::expected<void, std::string>
	{
		destroy_thread_pool();

		std::scoped_lock<std::mutex> lock(mutex_);

		thread_pool_ = std::make_shared<ThreadPool>(thread_pool_title);
		thread_pool_->thread_title(id_);

		thread_pool_->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::Top }));
		for (uint16_t i = 0; i < high_priority_count_; ++i)
		{
			thread_pool_->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::High }));
		}
		for (uint16_t i = 0; i < normal_priority_count_; ++i)
		{
			thread_pool_->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::Normal, JobPriorities::High }));
		}
		for (uint16_t i = 0; i < low_priority_count_; ++i)
		{
			thread_pool_->push(std::make_shared<ThreadWorker>(std::vector<JobPriorities>{ JobPriorities::Low, JobPriorities::High, JobPriorities::Normal }));
		}
		auto started = thread_pool_->start();
		if (!started)
		{
			thread_pool_.reset();
		}
		return started;
	}

	auto DataHandler::thread_pool(void) -> std::shared_ptr<ThreadPool>
	{
		std::scoped_lock lock(mutex_);
		return thread_pool_;
	}

	auto DataHandler::destroy_thread_pool(void) -> void
	{
		std::shared_ptr<ThreadPool> pool;
		{
			std::scoped_lock<std::mutex> lock(mutex_);

			if (thread_pool_ == nullptr)
			{
				return;
			}

			pool = thread_pool_;
			thread_pool_.reset();
			pending_file_results_ = 0;
		}

		Logger::handle().write(LogTypes::Sequence, "attempt to call destroy_thread_pool on DataHandler");

		pool->stop(true);
		pool.reset();
	}

	auto DataHandler::buffer_size(size_t size) -> void
	{
		if (size < MIN_RECEIVING_BUFFER_SIZE)
		{
			size = MIN_RECEIVING_BUFFER_SIZE;
		}

		// Cancelled reads on a previous socket still own their destination until completion.
		if (buffer_size_ != size || receiving_buffers_.use_count() > 1)
		{
			receiving_buffers_ = std::make_shared<uint8_t[]>(size);
		}

		buffer_size_ = size;
	}

	auto DataHandler::buffer_size(void) const -> size_t { return buffer_size_; }

	auto DataHandler::socket(std::shared_ptr<boost::asio::ip::tcp::socket> new_socket) -> void
	{
		std::scoped_lock<std::mutex> lock(mutex_);

		socket_ = new_socket;
		if (socket_ && socket_->is_open())
		{
			try
			{
				strand_ = std::make_shared<boost::asio::strand<boost::asio::any_io_executor>>(socket_->get_executor());
			}
			catch (...)
			{
				strand_.reset();
			}
		}
		else
		{
			strand_.reset();
		}
	}

	auto DataHandler::socket(void) -> std::shared_ptr<boost::asio::ip::tcp::socket>
	{
		std::scoped_lock<std::mutex> lock(mutex_);
		return socket_;
	}

	auto DataHandler::destroy_socket(void) -> void
	{
		std::shared_ptr<boost::asio::ip::tcp::socket> sock;
		{
			std::scoped_lock<std::mutex> lock(mutex_);

			if (socket_ == nullptr)
			{
				return;
			}

			sock = socket_;
			socket_.reset();
			strand_.reset();
		}

		// Shutdown wakes a blocked writer. The last outstanding I/O operation releases the socket.
		boost::system::error_code ec;
		sock->shutdown(boost::asio::ip::tcp::socket::shutdown_both, ec);
	}

	auto DataHandler::condition(ConnectConditions new_condition, bool by_itself) -> void
	{
		ConnectConditions expected = condition_.load();
		do
		{
			if (expected == new_condition)
			{
				return;
			}
		} while (!condition_.compare_exchange_weak(expected, new_condition));

#ifdef _DEBUG
		Logger::handle().write(LogTypes::Debug, std::format("connection condition : {}", (uint8_t)new_condition));
#endif

		if (new_condition == ConnectConditions::Expired)
		{
			disconnected(by_itself);
		}
	}

	auto DataHandler::finish_handshake(ConnectConditions result) -> bool
	{
		auto expected = ConnectConditions::Waiting;
		if (!condition_.compare_exchange_strong(expected, result))
		{
			return false;
		}
		if (result == ConnectConditions::Expired)
		{
			disconnected(false);
		}
		return true;
	}

	auto DataHandler::condition(void) -> const ConnectConditions { return condition_.load(); }

	auto DataHandler::send(DataModes mode, const std::vector<uint8_t>& data) -> std::expected<void, std::string> { return enqueue_frame(thread_pool(), mode, data); }

	auto DataHandler::enqueue_frame(const std::shared_ptr<ThreadPool>& pool,
									DataModes mode,
									const std::vector<uint8_t>& data,
									const std::vector<std::shared_ptr<Job>>& files) -> std::expected<void, std::string>
	{
		if (!pool || condition() == ConnectConditions::Expired)
		{
			return std::unexpected("connection is not active");
		}

		auto frame = encode_frame(mode, data);
		if (!frame)
		{
			return std::unexpected(frame.error());
		}

		// Socket ownership must enter the queue before teardown can detach the pool.
		std::scoped_lock lock(mutex_);
		const auto state = condition();
		if (!socket_ || pool != thread_pool_ || state == ConnectConditions::Expired || (mode != DataModes::Connection && state != ConnectConditions::Confirmed))
		{
			return std::unexpected("connection changed while preparing the frame");
		}

		// Keep each file's slot while a Low worker reads and encodes its result.
		const bool file_result = mode == DataModes::File && files.empty();
		if (file_result && pending_file_results_ == 0)
		{
			return std::unexpected("file result without a pending transfer");
		}
		if (mode != DataModes::Connection && !file_result)
		{
			const auto pending = pool->job_pool()->job_count({ JobPriorities::Top }) + pending_file_results_;
			if (pending >= MAX_PENDING_SEND_JOBS - files.size())
			{
				return std::unexpected("backpressure: too many pending send jobs");
			}
		}
		auto result = pool->push(std::make_shared<SendingJob>(socket_, start_code_tag_, *frame, end_code_tag_, buffer_size_));
		if (!result)
		{
			return result;
		}
		if (file_result)
		{
			--pending_file_results_;
		}
		for (const auto& file : files)
		{
			if (auto queued = pool->push(file); !queued)
			{
				return queued;
			}
			++pending_file_results_;
		}
		return {};
	}

	auto DataHandler::encode_frame(DataModes mode, const std::vector<uint8_t>& data) -> std::expected<std::vector<uint8_t>, std::string>
	{
		if (data.empty())
		{
			return std::unexpected("frame data is empty");
		}
		if (data.size() > MAX_FRAME_SIZE - frame_header_bytes)
		{
			return std::unexpected("frame exceeds the size limit");
		}

		std::vector<uint8_t> sending_data;
		sending_data.reserve(data.size() + frame_header_bytes);
		Combiner::append(sending_data, { static_cast<uint8_t>(mode) });
		Combiner::append(sending_data, data);

#ifdef USE_ENCRYPT_MODULE
		if (mode != DataModes::Connection && encrypt_mode())
		{
			auto encrypted = Encryptor::encryption(sending_data, key(), iv());
			if (!encrypted)
			{
				return std::unexpected(encrypted.error());
			}
			sending_data = std::move(*encrypted);
		}
#endif
		if (sending_data.size() > MAX_FRAME_SIZE)
		{
			return std::unexpected("frame exceeds the size limit");
		}
		auto compressed = Compressor::compression(sending_data, frame_block_bytes);
		if (compressed && compressed->size() > MAX_FRAME_SIZE)
		{
			return std::unexpected("compressed frame exceeds the size limit");
		}
		return compressed;
	}

	auto DataHandler::read_exactly(size_t size, std::function<void(const uint8_t*)> next) -> void
	{
		if (condition() == ConnectConditions::Expired)
		{
			return;
		}

		auto sock = socket();
		if (!sock)
		{
			condition(ConnectConditions::Expired);
			return;
		}

		// Asio borrows the socket and buffer until completion, including cancelled reads.
		auto handler = [this, guard = self_guard_, sock, buffer = receiving_buffers_, size, next = std::move(next)](boost::system::error_code ec, size_t length)
		{
			auto owner = guard.lock();
			if (!owner)
			{
				return;
			}
			std::scoped_lock completion_lock(io_completion_mutex_);
			if (socket() != sock || condition() == ConnectConditions::Expired)
			{
				return;
			}
			if (ec || length != size)
			{
				condition(ConnectConditions::Expired);
				Logger::handle().write(LogTypes::Debug, std::format("expired connection : {}", ec.message()));
				return;
			}
			next(buffer.get());
		};

		auto destination = boost::asio::buffer(receiving_buffers_.get(), size);
		if (auto executor = strand())
		{
			boost::asio::async_read(*sock, destination, boost::asio::bind_executor(*executor, std::move(handler)));
		}
		else
		{
			boost::asio::async_read(*sock, destination, std::move(handler));
		}
	}

	auto DataHandler::read_start_code(uint8_t matched_index) -> void
	{
		if (matched_index == start_code_tag_.size())
		{
			received_data_.clear();
			read_length_code();
			return;
		}

		read_exactly(1, [this, matched_index](const uint8_t* data) { read_start_code(*data == start_code_tag_[matched_index] ? matched_index + 1 : 0); });
	}

	auto DataHandler::read_length_code(void) -> void
	{
		read_exactly(LENGTH_SIZE,
					 [this](const uint8_t* data)
					 {
						 uint64_t target_length = 0;
						 std::memcpy(&target_length, data, LENGTH_SIZE);
						 if (target_length > MAX_FRAME_SIZE)
						 {
							 Logger::handle().write(LogTypes::Error,
													std::format("drop frame: declared length {} exceeds MAX_FRAME_SIZE {}", target_length, MAX_FRAME_SIZE));
							 condition(ConnectConditions::Expired);
							 return;
						 }
						 read_data(static_cast<size_t>(target_length));
					 });
	}

	auto DataHandler::read_data(size_t remained_data_length) -> void
	{
		if (remained_data_length == 0)
		{
			read_end_code();
			return;
		}

		const size_t chunk = std::min(buffer_size_, remained_data_length);
		read_exactly(chunk,
					 [this, remained_data_length, chunk](const uint8_t* data)
					 {
						 received_data_.insert(received_data_.end(), data, data + chunk);
						 read_data(remained_data_length - chunk);
					 });
	}

	auto DataHandler::read_end_code(uint8_t matched_index) -> void
	{
		if (matched_index == end_code_tag_.size())
		{
			auto pool = thread_pool();
			auto sock = socket();
			if (!pool || !sock)
			{
				return;
			}
			// Keep run() active while the worker processes this frame before starting the next read.
			auto job = std::make_shared<Job>(
				JobPriorities::Low, received_data_,
				[this, work = boost::asio::make_work_guard(sock->get_executor())](const std::vector<uint8_t>& frame)
				{
					auto result = decompress_message(frame);
					read_start_code();
					return result;
				},
				"decompress_message");
			received_data_.clear();
			if (!pool->push(job))
			{
				condition(ConnectConditions::Expired);
			}
			return;
		}

		read_exactly(1,
					 [this, matched_index](const uint8_t* data)
					 {
						 if (*data != end_code_tag_[matched_index])
						 {
							 Logger::handle().write(LogTypes::Warning, "drop read data : not matched end code");
							 read_start_code();
							 return;
						 }
						 read_end_code(matched_index + 1);
					 });
	}

	auto DataHandler::decompress_message(const std::vector<uint8_t>& data) -> std::expected<void, std::string>
	{
		if (condition() == ConnectConditions::Expired)
		{
			return std::unexpected("connection has expired");
		}

		auto pool = thread_pool();
		if (!pool)
		{
			return std::unexpected("thread pool has no handle");
		}

		auto buffer = Compressor::decompression(data, frame_block_bytes, MAX_FRAME_SIZE);
		if (!buffer)
		{
			return std::unexpected(buffer.error());
		}

#ifdef USE_ENCRYPT_MODULE
		if (encrypt_mode() && condition() != ConnectConditions::Waiting)
		{
			buffer = Encryptor::decryption(*buffer, key(), iv());
			if (!buffer)
			{
				return std::unexpected(buffer.error());
			}
		}
#endif

		ReceivingJob received(*buffer,
							  [this, &pool](DataModes mode, const std::vector<uint8_t>& payload) -> std::expected<void, std::string>
							  {
								  if (mode != DataModes::Connection && condition() != ConnectConditions::Confirmed)
								  {
									  condition(ConnectConditions::Expired);
									  return std::unexpected("cannot receive application data before connection confirmation");
								  }
								  if (mode == DataModes::File || mode == DataModes::Connection)
								  {
									  return received_data(mode, payload);
								  }
								  // Application handlers may send or wait for another message on the same connection.
								  return pool->push(std::make_shared<Job>(JobPriorities::High, payload,
																		  std::bind(&DataHandler::received_data, this, mode, std::placeholders::_1), "received_data"));
							  });
		return received.work();
	}
}
