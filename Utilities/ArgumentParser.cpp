#include "ArgumentParser.h"

#include "Converter.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <concepts>
#include <format>
#include <string_view>

#include <boost/dll/runtime_symbol_info.hpp>

namespace Utilities
{
	namespace
	{
		auto trim(std::string_view text) -> std::string_view
		{
			constexpr std::string_view spaces = " \t\n\r\f\v";
			const auto first = text.find_first_not_of(spaces);
			if (first == std::string_view::npos)
			{
				return {};
			}
			return text.substr(first, text.find_last_not_of(spaces) - first + 1);
		}

		template <std::integral Integer> auto parse_integer(std::string_view text) -> std::optional<Integer>
		{
			text = trim(text);
			if (text.starts_with('+'))
			{
				text.remove_prefix(1);
				if (text.starts_with('-'))
				{
					return std::nullopt;
				}
			}
			if (text.empty())
			{
				return std::nullopt;
			}

			Integer value{};
			const auto end = text.data() + text.size();
			const auto [next, error] = std::from_chars(text.data(), end, value);
			if (error != std::errc{} || next != end)
			{
				return std::nullopt;
			}
			return value;
		}
	}

	ArgumentParser::ArgumentParser(int32_t argc, char* argv[]) { arguments_ = parse(argc, argv); }

	ArgumentParser::ArgumentParser(int32_t argc, wchar_t* argv[]) { arguments_ = parse(argc, argv); }

	auto ArgumentParser::program_folder(void) const -> std::string { return program_folder_; }

	auto ArgumentParser::program_name(void) const -> std::string { return program_name_; }

	auto ArgumentParser::to_string(const std::string& key) const -> std::optional<std::string>
	{
		auto target = arguments_.find(key);
		if (target == arguments_.end())
		{
			return std::nullopt;
		}

		return target->second;
	}

	auto ArgumentParser::to_array(const std::string& key) const -> std::optional<std::vector<std::string>>
	{
		auto target = arguments_.find(key);
		if (target == arguments_.end())
		{
			return std::nullopt;
		}

		std::vector<std::string> result;
		for (const auto& item : Converter::split(target->second, ","))
		{
			if (auto value = trim(item); !value.empty())
			{
				result.emplace_back(value);
			}
		}
		return result;
	}

	auto ArgumentParser::to_bool(const std::string& key) const -> std::optional<bool>
	{
		return to_string(key).transform(
			[](std::string value)
			{
				std::ranges::transform(value, value.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
				return value == "true";
			});
	}

	auto ArgumentParser::to_short(const std::string& key) const -> std::optional<int16_t> { return to_string(key).and_then(parse_integer<int16_t>); }

	auto ArgumentParser::to_ushort(const std::string& key) const -> std::optional<uint16_t> { return to_string(key).and_then(parse_integer<uint16_t>); }

	auto ArgumentParser::to_int(const std::string& key) const -> std::optional<int32_t> { return to_string(key).and_then(parse_integer<int32_t>); }

	auto ArgumentParser::to_uint(const std::string& key) const -> std::optional<uint32_t> { return to_string(key).and_then(parse_integer<uint32_t>); }

	auto ArgumentParser::to_long(const std::string& key) const -> std::optional<int64_t> { return to_string(key).and_then(parse_integer<int64_t>); }

	auto ArgumentParser::to_ulong(const std::string& key) const -> std::optional<uint64_t> { return to_string(key).and_then(parse_integer<uint64_t>); }

	auto ArgumentParser::parse(int32_t argc, char* argv[]) -> std::map<std::string, std::string>
	{
		std::vector<std::string> arguments;
		for (int32_t index = 1; index < argc; ++index)
		{
			arguments.emplace_back(argv[index]);
		}

		return parse(arguments);
	}

	auto ArgumentParser::parse(int32_t argc, wchar_t* argv[]) -> std::map<std::string, std::string>
	{
		std::vector<std::string> arguments;
		for (int32_t index = 1; index < argc; ++index)
		{
			arguments.push_back(Converter::to_string(argv[index]));
		}

		return parse(arguments);
	}

	auto ArgumentParser::parse(const std::vector<std::string>& arguments) -> std::map<std::string, std::string>
	{
		const auto program_path = boost::dll::program_location();
		program_name_ = program_path.string();
		program_folder_ = std::format("{}/", program_path.parent_path().string());

		std::map<std::string, std::string> result;
		for (size_t index = 0; index < arguments.size(); ++index)
		{
			const auto& argument_id = arguments[index];
			if (!argument_id.starts_with("--"))
			{
				continue;
			}
			if (const auto separator = argument_id.find('='); separator != std::string::npos)
			{
				result.insert_or_assign(argument_id.substr(0, separator), argument_id.substr(separator + 1));
				continue;
			}
			if (argument_id == "--help" || argument_id == "--version")
			{
				result.emplace(argument_id, argument_id == "--help" ? "display help" : "display version");
				continue;
			}
			if (index + 1 >= arguments.size() || arguments[index + 1].starts_with("--"))
			{
				result.insert_or_assign(argument_id, std::string{});
				continue;
			}

			result.insert_or_assign(argument_id, arguments[++index]);
		}
		return result;
	}
}
