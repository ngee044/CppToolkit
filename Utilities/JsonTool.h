#pragma once

#include <ostream>
#include <string>

#include <boost/json.hpp>
#include <boost/version.hpp>

static_assert(BOOST_VERSION >= 109300, "CppToolkit requires Boost 1.93.0 or newer. Check the include path order.");

namespace Utilities
{
	class JsonTool
	{
	public:
		static auto pretty_print(std::ostream& output_stream, const boost::json::value& value, int indent_width = 2, int depth = 0) -> void;
		static auto pretty_format(const boost::json::value& value, int indent_width = 2, int depth = 0) -> std::string;
	};
}
