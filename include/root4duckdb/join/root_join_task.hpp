#ifndef ROOT4DUCKDB_JOIN_ROOT_JOIN_TASK_HPP
#define ROOT4DUCKDB_JOIN_ROOT_JOIN_TASK_HPP

#include "root4duckdb/dataset/root_dataset_scan_types.hpp"

namespace duckdb::rootlake
{

struct RootJoinTask
{
    RootBasketTask left;
    RootBasketTask right;
    uint64_t begin = 0;
    uint64_t end = 0;
};

} // namespace duckdb::rootlake

#endif
