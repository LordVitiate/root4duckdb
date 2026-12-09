#ifndef ROOT4DUCKDB_JOIN_ROOT_JOIN_GLOBAL_STATE_HPP
#define ROOT4DUCKDB_JOIN_ROOT_JOIN_GLOBAL_STATE_HPP

#include "root4duckdb/join/root_join_task.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "duckdb/function/table_function.hpp"

#include <atomic>
#include <vector>

namespace duckdb::rootlake
{

struct RootJoinGlobalState final : GlobalTableFunctionState
{
    std::vector<RootFilePlan> left_file_plans;
    std::vector<RootFilePlan> right_file_plans;
    std::vector<RootJoinTask> tasks;
    std::vector<RootFileTaskGroup> task_groups;
    std::atomic<idx_t> next_group{0};
    idx_t worker_limit = 1;
    uint64_t indexed_bytes = 0;
    bool reader_timing_enabled = RootDiagnosticEnabled("ROOT4DUCKDB_READER_TIMING");
    RootAtomicTimingStage reader_scan_timing;
    RootAtomicTimingStage reader_decode_timing;
    RootAtomicTimingStage reader_prepare_timing;

    idx_t MaxThreads() const override;
};

} // namespace duckdb::rootlake

#endif
