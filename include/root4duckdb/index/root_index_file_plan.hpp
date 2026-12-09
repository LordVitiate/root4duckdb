#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_FILE_PLAN_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_FILE_PLAN_HPP

#include "root4duckdb/core/root_file_metadata.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

struct RootIndexFilePlan
{
    std::string path;
    uint64_t entries = 0;
    uint64_t event_base = 0;
    RootSourceIdentity identity;
    std::vector<std::string> paths_to_index;
    std::string error;
};

} // namespace duckdb::rootlake

#endif
