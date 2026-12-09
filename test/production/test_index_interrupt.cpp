#include "duckdb.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <iostream>
#include <string>
#include <thread>

namespace
{

std::string QuoteSQL(const char* input)
{
    std::string result = "'";
    for (const char c : std::string(input))
    {
        result += c == '\'' ? "''" : std::string(1, c);
    }
    return result + "'";
}

bool Execute(duckdb_connection connection, const std::string& sql)
{
    duckdb_result result{};
    const auto state = duckdb_query(connection, sql.c_str(), &result);
    duckdb_destroy_result(&result);
    return state == DuckDBSuccess;
}

}

int main(int argc, char** argv)
{
    if (argc != 5)
    {
        std::cerr << "Usage: test_index_interrupt EXTENSION ROOT_GLOB DICTIONARY OUTPUT\n";
        return 2;
    }
    duckdb_config config = nullptr;
    if (duckdb_create_config(&config) != DuckDBSuccess ||
        duckdb_set_config(config, "allow_unsigned_extensions", "true") != DuckDBSuccess)
    {
        duckdb_destroy_config(&config);
        return 2;
    }
    duckdb_database database = nullptr;
    const auto opened = duckdb_open_ext(":memory:", &database, config, nullptr);
    duckdb_destroy_config(&config);
    if (opened != DuckDBSuccess)
    {
        return 2;
    }
    duckdb_connection connection = nullptr;
    if (duckdb_connect(database, &connection) != DuckDBSuccess)
    {
        duckdb_close(&database);
        return 2;
    }
    int outcome = 1;
    if (Execute(connection, "LOAD " + QuoteSQL(argv[1])) && Execute(connection, "LOAD parquet"))
    {
        const std::string sql =
            "SELECT count(*) FROM root_build_index(" + QuoteSQL(argv[2]) +
            ", 'Events', '[\"/TestEvent/vecHit/u\"]', " + QuoteSQL(argv[4]) +
            ", dictionary := " + QuoteSQL(argv[3]) +
            ", reader_mode := 'serialized', index_threads := 4, max_in_flight_files := 4, "
            "catalog_mode := 'sqlite', allow_partial := false, resume := true)";
        std::atomic<bool> done{false};
        duckdb_state state = DuckDBError;
        std::string error;
        std::thread worker([&]()
        {
            duckdb_result result{};
            state = duckdb_query(connection, sql.c_str(), &result);
            if (state != DuckDBSuccess)
            {
                const char* message = duckdb_result_error(&result);
                error = message ? message : "";
            }
            duckdb_destroy_result(&result);
            done.store(true);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const bool finished_before_interrupt = done.load();
        if (!finished_before_interrupt)
        {
            duckdb_interrupt(connection);
        }
        worker.join();
        std::transform(error.begin(), error.end(), error.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (finished_before_interrupt)
        {
            std::cerr << "ROOT index finished before cancellation test\n";
        }
        else if (state != DuckDBError || error.find("interrupt") == std::string::npos)
        {
            std::cerr << "ROOT index did not report interruption: " << error << '\n';
        }
        else if (Execute(connection, "SELECT 1"))
        {
            outcome = 0;
        }
    }
    duckdb_disconnect(&connection);
    duckdb_close(&database);
    if (outcome == 0)
    {
        std::cout << "ROOT index cancellation passed\n";
    }
    return outcome;
}
