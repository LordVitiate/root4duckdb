#include "root4duckdb/dataset/root_dataset_global_state.hpp"

#include <algorithm>

namespace duckdb::rootlake
{

DatasetGlobalState::DatasetGlobalState(Allocator& allocator)
    : planner_allocator(allocator), tasks(planner_allocator), task_groups(planner_allocator)
{
}
idx_t DatasetGlobalState::MaxThreads() const
{
    if (metadata_count_only)
    {
        return 1;
    }
    return std::max<idx_t>(
        1, std::min<idx_t>(worker_limit, std::min<idx_t>(task_groups.size(),
                                                         static_cast<idx_t>(GlobalTableFunctionState::MAX_THREADS))));
}

} // namespace duckdb::rootlake
