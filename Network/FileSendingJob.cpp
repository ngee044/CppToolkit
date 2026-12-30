#include "FileSendingJob.h"

#include "File.h"
#include "NetworkConstexpr.h"
#include "Combiner.h"

#include <filesystem>
#include <locale>

using namespace Thread;
using namespace Utilities;

namespace Network
{
	FileSendingJob::FileSendingJob(const std::vector<uint8_t>& file_information,
								   const std::function<std::expected<void, std::string>(DataModes, const std::vector<uint8_t>&)>& callback)
		: Job(JobPriorities::Low, file_information, "FileSendingJob"), sending_callback_(callback)
	{
	}

	FileSendingJob::~FileSendingJob(void) {}

	auto FileSendingJob::make_packet(const std::vector<uint8_t>& guid,
									 const std::vector<uint8_t>& index,
									 const std::vector<uint8_t>& message,
									 const std::vector<uint8_t>* contents) -> std::vector<uint8_t>
	{
		std::vector<uint8_t> data;
		Combiner::append(data, guid);
		Combiner::append(data, { static_cast<uint8_t>(contents ? FileModes::Success : FileModes::Failure) });
		Combiner::append(data, index);
		Combiner::append(data, message);
		if (contents)
		{
			Combiner::append(data, *contents);
		}
		return data;
	}

	auto FileSendingJob::working(void) -> std::expected<void, std::string>
	{
		if (sending_callback_ == nullptr)
		{
			return std::unexpected("cannot complete FileSendingJob with null callback");
		}

		const auto& file_information = get_data();
		if (file_information.empty())
		{
			return std::unexpected("cannot complete FileSendingJob with null data");
		}

		size_t index = 0;
		auto guid = Combiner::divide(file_information, index);
		auto file_index = Combiner::divide(file_information, index);
		const auto path_bytes = Combiner::divide(file_information, index);
		const std::string file_path(path_bytes.begin(), path_bytes.end());
		auto file_message = Combiner::divide(file_information, index);

		std::error_code error;
		const auto size = std::filesystem::file_size(file_path, error);
		if (!error && size < MAX_FRAME_SIZE)
		{
			File source(file_path, std::ios::in | std::ios::binary, std::locale{});
			auto contents = source.read_bytes(0, static_cast<size_t>(size) + 1);
			if (contents && contents->size() == size && sending_callback_(DataModes::File, make_packet(guid, file_index, file_message, &*contents)))
			{
				return {};
			}
		}

		// The receiver counts a result for every index, including frames rejected during encoding.
		return sending_callback_(DataModes::File, make_packet(guid, file_index, file_message, nullptr));
	}
}
