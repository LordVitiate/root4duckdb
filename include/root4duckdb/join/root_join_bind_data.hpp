#ifndef ROOT4DUCKDB_JOIN_ROOT_JOIN_BIND_DATA_HPP
#define ROOT4DUCKDB_JOIN_ROOT_JOIN_BIND_DATA_HPP

#include "duckdb/function/table_function.hpp"

#include <memory>
#include <vector>

namespace duckdb::rootlake
{

struct RootJoinColumn
{
    bool left = true;
    column_t column = 0;
    LogicalType type;
};

struct RootJoinBindData final : TableFunctionData
{
    unique_ptr<FunctionData> left;
    unique_ptr<FunctionData> right;
    std::vector<RootJoinColumn> columns;
    idx_t key_depth = 0;

    unique_ptr<FunctionData> Copy() const override;
    bool Equals(const FunctionData& other) const override;
    bool SupportStatementCache() const override;
};

} // namespace duckdb::rootlake

#endif
