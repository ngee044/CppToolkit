#include <iostream>

#include "File.h"
#include "Logger.h"
#include "Converter.h"
#include "PostgresDB.h"
#include "ArgumentParser.h"
#include "SampleOptions.h"

#include <format>
#include <expected>
#include <filesystem>

#include <string>
#include <type_traits>
#include <variant>
#include <vector>

using namespace Utilities;
using namespace Database;

auto parse_arguments(ArgumentParser& arguments) -> void;
auto run_query() -> std::expected<void, std::string>;
auto print_help_message() -> void;

#ifdef _DEBUG
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Sequence;
#else
LogTypes write_file_ = LogTypes::None;
LogTypes write_console_ = LogTypes::Information;
#endif

std::string user_name_ = "";
std::string db_name_ = "";
std::string db_password_ = "";
std::string host_ = "localhost";
int port_ = 5433;
std::string query_;
std::string query_file_;
std::string output_file_;
std::string operation_ = "select";

auto join_strings(const std::vector<std::string>& values) -> std::string
{
	std::string result;
	for (size_t i = 0; i < values.size(); ++i)
	{
		if (i != 0)
		{
			result += ", ";
		}

		result += values[i];
	}

	return result;
}

auto main(int32_t argc, char* argv[]) -> int32_t
{
	ArgumentParser arguments(argc, argv);
	if (arguments.to_string("--help"))
	{
		print_help_message();
		return 0;
	}
	if (!Samples::parse_log_levels(arguments, write_console_, write_file_))
	{
		return 1;
	}
	parse_arguments(arguments);

	if (user_name_.empty() || db_name_.empty() || db_password_.empty())
	{
		std::cout << "Error: Invalid database connection details." << std::endl;
		print_help_message();
		return argc == 1 ? 0 : 1;
	}

	if (host_.empty() || port_ == 0)
	{
		std::cerr << "Error: Invalid host or port.\n";
		print_help_message();
		return 1;
	}

	if (operation_ != "select" && operation_ != "insert" && operation_ != "update" && operation_ != "delete")
	{
		std::cout << "Error: Invalid operation type." << std::endl;
		print_help_message();
		return 1;
	}

	if (query_file_.empty() && (query_.empty() || arguments.to_string("--query_file")))
	{
		std::cout << "Error: No query specified." << std::endl;
		print_help_message();
		return 1;
	}

	Logger::handle().file_mode(write_file_);
	Logger::handle().console_mode(write_console_);
	Logger::handle().log_root(arguments.program_folder());

	Logger::handle().start("DatabaseClient");

	auto result = run_query();
	if (!result)
	{
		Logger::handle().write(LogTypes::Error, result.error());
	}
	Logger::handle().stop();
	Logger::destroy();

	return result ? 0 : 1;
}

auto run_query() -> std::expected<void, std::string>
{
	if (!query_file_.empty())
	{
		if (operation_ == "select" && !output_file_.empty())
		{
			std::error_code error;
			if (std::filesystem::exists(output_file_, error) && std::filesystem::equivalent(query_file_, output_file_, error))
			{
				return std::unexpected("The output file must differ from the query file.");
			}
			if (error)
			{
				return std::unexpected(std::format("Failed to compare query and output files: {}", error.message()));
			}
		}
		File file;
		if (auto opened = file.open(query_file_, std::ios::binary | std::ios::in); !opened)
		{
			return std::unexpected(std::format("Failed to open query file: {}", opened.error()));
		}
		auto bytes = file.read_bytes();
		if (!bytes)
		{
			return std::unexpected(std::format("Failed to read query file: {}", bytes.error()));
		}
		query_ = Converter::to_string(*bytes);
		if (query_.empty())
		{
			return std::unexpected("No query specified in query file.");
		}
	}

	if (query_.contains('\0'))
	{
		return std::unexpected("Query contains an embedded NUL byte.");
	}

	PostgresDB database(std::format("user={} dbname={} password={} host={} port={}", user_name_, db_name_, db_password_, host_, port_));
	if (operation_ != "select")
	{
		if (auto result = database.execute_query(query_); !result)
		{
			return std::unexpected(std::format("Query execution failed: {}", result.error()));
		}
		Logger::handle().write(LogTypes::Information, "Query executed successfully.");
		return {};
	}

	auto rows = database.execute_query_and_get_result(query_);
	if (!rows)
	{
		return std::unexpected(std::format("Query execution failed: {}", rows.error()));
	}

	const auto print_rows = [&rows](File* output) -> std::expected<void, std::string>
	{
		for (const auto& row : *rows)
		{
			std::string row_string;
			for (const auto& column : row)
			{
				std::visit(
					[&](const auto& value)
					{
						if constexpr (std::is_same_v<std::decay_t<decltype(value)>, std::vector<std::string>>)
						{
							row_string += std::format("{{{}}}", join_strings(value));
						}
						else
						{
							row_string += std::format("{} ", value);
						}
					},
					column);
			}
			Logger::handle().write(LogTypes::Information, std::format("Row: {}", row_string));
			if (output != nullptr)
			{
				if (auto written = output->write_lines(std::vector<std::string>{ row_string }, true); !written)
				{
					return std::unexpected(std::format("Failed to write output file: {}", written.error()));
				}
			}
		}
		return {};
	};
	if (output_file_.empty())
	{
		return print_rows(nullptr);
	}

	auto saved = File::replace(output_file_, [&print_rows](File& output) { return print_rows(&output); });
	if (!saved)
	{
		return std::unexpected(std::format("Failed to save output file: {}", saved.error()));
	}
	Logger::handle().write(LogTypes::Information, std::format("Results written to file: {}", output_file_));
	return {};
}

auto parse_arguments(ArgumentParser& arguments) -> void
{
	if (arguments.to_string("--port"))
	{
		port_ = arguments.to_ushort("--port").value_or(0);
	}

	auto string_target = arguments.to_string("--user");
	if (string_target != std::nullopt)
	{
		user_name_ = string_target.value();
	}

	string_target = arguments.to_string("--dbname");
	if (string_target != std::nullopt)
	{
		db_name_ = string_target.value();
	}

	string_target = arguments.to_string("--password");
	if (string_target != std::nullopt)
	{
		db_password_ = string_target.value();
	}

	string_target = arguments.to_string("--host");
	if (string_target != std::nullopt)
	{
		host_ = string_target.value();
	}

	string_target = arguments.to_string("--query");
	if (string_target != std::nullopt)
	{
		query_ = string_target.value();
	}

	string_target = arguments.to_string("--query_file");
	if (string_target != std::nullopt)
	{
		query_file_ = string_target.value();
	}

	string_target = arguments.to_string("--output_file");
	if (string_target != std::nullopt)
	{
		output_file_ = string_target.value();
	}

	string_target = arguments.to_string("--operation");
	if (string_target != std::nullopt)
	{
		operation_ = string_target.value();
	}
}

auto print_help_message() -> void
{
	std::cout << "Usage: DatabaseClient [OPTIONS]" << std::endl;
	std::cout << "Options:" << std::endl;
	std::cout << "  --help                    Show this help message and exit" << std::endl;
	std::cout << "  --user <username>         Database user name" << std::endl;
	std::cout << "  --dbname <dbname>         Database name" << std::endl;
	std::cout << "  --password <password>     Database password" << std::endl;
	std::cout << "  --host <hostname>         Database host (default: localhost)" << std::endl;
	std::cout << "  --port <port>             Database port (default: 5433)" << std::endl;
	std::cout << "  --query <query>           SQL query to execute" << std::endl;
	std::cout << "  --query_file <filename>   File containing SQL query to execute" << std::endl;
	std::cout << "  --operation <operation>   Operation type: select, insert, update, delete (default: select)" << std::endl;
	std::cout << "  --output_file <filename>  File to write query results (for select operations)" << std::endl;
	std::cout << "  --write_console_log <level> Console log level (default: 6 in Debug, 4 in Release)" << std::endl;
	std::cout << "  --write_file_log <level>  File log level (default: 0)" << std::endl;
	std::cout << std::endl;
	std::cout << "Note: At least one of --query or --query_file must be provided." << std::endl;
	std::cout << "      Database connection details (user, dbname, password, host, port) are required." << std::endl;
	std::cout << std::endl;
	std::cout << "Examples:" << std::endl;
	std::cout << "1. Execute a SELECT query and display results:" << std::endl;
	std::cout << "   DatabaseClient --user myuser --dbname mydb --password mypass --host myhost --port 5432 \\" << std::endl;
	std::cout << "                  --query \"SELECT * FROM mytable\"" << std::endl;
	std::cout << std::endl;
	std::cout << "2. Execute an INSERT query from a file:" << std::endl;
	std::cout << "   DatabaseClient --user myuser --dbname mydb --password mypass --host myhost --port 5432 \\" << std::endl;
	std::cout << "                  --query_file insert_data.sql --operation insert" << std::endl;
	std::cout << std::endl;
	std::cout << "3. Execute a SELECT query and save results to a file:" << std::endl;
	std::cout << "   DatabaseClient --user myuser --dbname mydb --password mypass --host myhost --port 5432 \\" << std::endl;
	std::cout << "                  --query \"SELECT * FROM mytable\" --output_file results.txt" << std::endl;
	std::cout << std::endl;
	std::cout << "4. Execute an UPDATE query:" << std::endl;
	std::cout << "   DatabaseClient --user myuser --dbname mydb --password mypass --host myhost --port 5432 \\" << std::endl;
	std::cout << "                  --query \"UPDATE mytable SET column1 = 'new_value' WHERE id = 1\" --operation update" << std::endl;
	std::cout << std::endl;
	std::cout << "5. Execute a DELETE query:" << std::endl;
	std::cout << "   DatabaseClient --user myuser --dbname mydb --password mypass --host myhost --port 5432 \\" << std::endl;
	std::cout << "                  --query \"DELETE FROM mytable WHERE id = 1\" --operation delete" << std::endl;
}
