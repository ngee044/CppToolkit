#pragma once

#include "Database.h"
#include "libpq-fe.h"

namespace Database
{
	class PostgresDB : public DatabaseInterface
	{
	public:
		PostgresDB(const std::string& conn_str);
		virtual ~PostgresDB();

		PostgresDB(const PostgresDB&) = delete;
		auto operator=(const PostgresDB&) -> PostgresDB& = delete;
		PostgresDB(PostgresDB&& other) noexcept;
		auto operator=(PostgresDB&& other) noexcept -> PostgresDB&;

		auto execute_query(const std::string& sql_query) -> std::expected<void, std::string> override;
		auto execute_query_and_get_result(const std::string& sql_query)
			-> std::expected<std::vector<std::vector<std::variant<int, double, std::string, std::vector<std::string>>>>, std::string> override;

		auto execute_command(const std::string& sql) -> std::expected<void, std::string>;
		auto escape_string(const std::string input) -> std::string;

		auto handler() -> PGconn* { return connection_; }

	protected:
		auto parse_postgres_array(const std::string& array_string) const -> std::vector<std::string>;

	private:
		auto validate_query(const std::string& sql) const -> std::expected<void, std::string>;

		PGconn* connection_;
	};
}