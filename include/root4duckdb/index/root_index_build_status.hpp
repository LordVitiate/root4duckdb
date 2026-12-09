#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILD_STATUS_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILD_STATUS_HPP

#include <cstdint>
#include <string>

namespace duckdb::rootlake
{

struct RootIndexBuildStatus
{
    std::string file_path;
    std::string file_id;
    std::string schema_id;
    uint64_t entries = 0;
    uint64_t flattened_values = 0;
    uint64_t baskets = 0;
    std::string status;
    std::string message;
};

} // namespace duckdb::rootlake

#endif
