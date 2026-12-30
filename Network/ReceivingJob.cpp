#include "ReceivingJob.h"

#include "Logger.h"
#include "Combiner.h"

#include <format>

using namespace Thread;
using namespace Utilities;

namespace Network
{
	ReceivingJob::ReceivingJob(const std::vector<uint8_t>& data, const std::function<std::expected<void, std::string>(DataModes, const std::vector<uint8_t>&)>& callback)
		: Job(JobPriorities::High, data, "ReceivingJob"), receiving_callback_(callback)
	{
	}

	ReceivingJob::~ReceivingJob(void) {}

	auto ReceivingJob::working(void) -> std::expected<void, std::string>
	{
		if (receiving_callback_ == nullptr)
		{
			return std::unexpected("cannot complete ReceivingJob with null callback");
		}

		auto data = get_data();
		if (data.empty())
		{
			return std::unexpected("cannot complete ReceivingJob with null data");
		}

		size_t index = 0;
		auto mode_data = Combiner::divide(data, index);
		auto array_data = Combiner::divide(data, index);
		if (mode_data.size() != 1)
		{
			return std::unexpected("cannot complete ReceivingJob with null data mode");
		}

		DataModes mode = (DataModes)mode_data[0];

		if (array_data.empty())
		{
			return std::unexpected("cannot complete ReceivingJob with empty data");
		}
		if (index != data.size())
		{
			return std::unexpected("unexpected trailing frame data");
		}

		return receiving_callback_(mode, array_data);
	}
}
