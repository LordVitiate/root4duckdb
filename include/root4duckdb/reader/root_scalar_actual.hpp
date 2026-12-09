#ifndef ROOT4DUCKDB_READER_ROOT_SCALAR_ACTUAL_HPP
#define ROOT4DUCKDB_READER_ROOT_SCALAR_ACTUAL_HPP

#include "duckdb/common/types/value.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace duckdb::rootlake
{

/// Exact scalar supplied to DuckDB table-filter evaluation.
struct RootScalarActual
{
    LogicalType type;
    bool is_null = false;
    double numeric = 0;
    uint64_t unsigned_value = 0;
    int64_t signed_value = 0;
    std::string string_value;

    static RootScalarActual Null(const LogicalType& type);
    static RootScalarActual Event(uint64_t value);
    static RootScalarActual Signed(int64_t value, const LogicalType& logical_type = LogicalType::BIGINT);
    static RootScalarActual Unsigned(uint64_t value, const LogicalType& logical_type = LogicalType::UBIGINT);
    static RootScalarActual Index(std::optional<int32_t> value);
    static RootScalarActual String(std::string value);
    static RootScalarActual Numeric(const LogicalType& logical_type, double value);
    Value ToValue() const;
};

} // namespace duckdb::rootlake

#endif
