#pragma once

#include "ArgumentParser.h"
#include "LogTypes.h"

#include <concepts>
#include <iostream>
#include <string>
#include <utility>

namespace Samples
{
	template <std::integral Integer> auto parse_count(const Utilities::ArgumentParser& arguments, const std::string& key, Integer& count) -> bool
	{
		if (!arguments.to_string(key))
		{
			return true;
		}

		const auto value = arguments.to_ulong(key);
		if (!value || !std::in_range<Integer>(*value))
		{
			std::cerr << "Invalid value for " << key << ".\n";
			return false;
		}

		count = static_cast<Integer>(*value);
		return true;
	}

	inline auto parse_log_levels(const Utilities::ArgumentParser& arguments, Utilities::LogTypes& console, Utilities::LogTypes& file) -> bool
	{
		const auto parse = [&](const std::string& key, Utilities::LogTypes& level)
		{
			if (!arguments.to_string(key))
			{
				return true;
			}

			const auto value = arguments.to_ushort(key);
			if (!value || *value > std::to_underlying(Utilities::LogTypes::Packet))
			{
				std::cerr << key << " must be an integer from 0 to 8.\n";
				return false;
			}
			level = static_cast<Utilities::LogTypes>(*value);
			return true;
		};

		return parse("--write_console_log", console) && parse("--write_file_log", file);
	}
} // namespace Samples
