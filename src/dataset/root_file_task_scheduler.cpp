#include "root4duckdb/dataset/root_file_task_scheduler.hpp"
#include "root4duckdb/dataset/root_dataset_scan_types.hpp"

namespace duckdb::rootlake
{

idx_t RootFileTaskGroupEnd(idx_t begin, idx_t task_count, const std::function<bool(idx_t)>& same_file)
{
    idx_t end = begin + 1;
    while (end < task_count && same_file(end))
    {
        ++end;
    }
    return end;
}

bool ClaimRootFileTask(const RootFileTaskGroup* groups, idx_t group_count, std::atomic<idx_t>& next_group,
                       idx_t& next_task, idx_t& group_end, idx_t& task_index, uint64_t& cache_bytes)
{
    if (next_task >= group_end)
    {
        const auto index = next_group.fetch_add(1, std::memory_order_relaxed);
        if (index >= group_count)
        {
            return false;
        }
        const auto& group = groups[index];
        next_task = group.begin;
        group_end = group.end;
        cache_bytes = group.cache_bytes;
    }
    task_index = next_task++;
    return true;
}

} // namespace duckdb::rootlake
