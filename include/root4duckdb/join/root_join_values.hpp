#ifndef ROOT4DUCKDB_JOIN_ROOT_JOIN_VALUES_HPP
#define ROOT4DUCKDB_JOIN_ROOT_JOIN_VALUES_HPP

#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/reader/root_numeric_buffer.hpp"

#include <cstdint>
#include <vector>

namespace duckdb::rootlake
{

struct RootJoinValues
{
    RootNumericBuffer values;
    std::vector<int32_t> indices;

    void Append(RootNumericBuffer& page, std::vector<int32_t>& flat, idx_t depth);
};

} // namespace duckdb::rootlake

#endif
