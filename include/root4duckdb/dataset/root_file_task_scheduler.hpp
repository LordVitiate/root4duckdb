#ifndef ROOT4DUCKDB_DATASET_ROOT_FILE_TASK_SCHEDULER_HPP
#define ROOT4DUCKDB_DATASET_ROOT_FILE_TASK_SCHEDULER_HPP

#include "duckdb/common/common.hpp"

#include <atomic>
#include <cstdint>
#include <functional>

namespace duckdb::rootlake
{

struct RootFileTaskGroup;

idx_t RootFileTaskGroupEnd(idx_t begin, idx_t task_count, const std::function<bool(idx_t)>& same_file);
bool ClaimRootFileTask(const RootFileTaskGroup* groups, idx_t group_count, std::atomic<idx_t>& next_group,
                       idx_t& next_task, idx_t& group_end, idx_t& task_index, uint64_t& cache_bytes);

} // namespace duckdb::rootlake

#endif
