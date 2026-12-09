#ifndef ROOT4DUCKDB_HISTOGRAM_ROOT_HISTOGRAM_TYPES_HPP
#define ROOT4DUCKDB_HISTOGRAM_ROOT_HISTOGRAM_TYPES_HPP

#include "root4duckdb/core/root_headers.hpp"
#include "duckdb/common/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

enum class RootHistogramView
{
    BINS,
    AXES,
    META
};

struct RootHistogramSchema
{
    std::vector<std::string> names;
    std::vector<LogicalType> types;
};

struct RootHistogramBinding
{
    std::string object_path;
    std::string class_name;
    RootHistogramView view = RootHistogramView::BINS;
    int32_t dimension = 0;
    bool is_profile = false;
    uint64_t row_count = 0;
    RootHistogramSchema schema;
};

const char* RootHistogramViewName(RootHistogramView view);

} // namespace duckdb::rootlake

#endif
