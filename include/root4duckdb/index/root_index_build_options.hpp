#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILD_OPTIONS_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILD_OPTIONS_HPP

#include "root4duckdb/reader/root_access_options.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

struct RootIndexBuildOptions
{
    std::string tree_name;
    std::vector<std::string> logical_paths;
    uint32_t bloom_bytes = 0;
    double bloom_false_positive_rate = 0.01;
    RootAccessOptions root_access;
};

} // namespace duckdb::rootlake

#endif
