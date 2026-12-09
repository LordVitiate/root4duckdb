#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_GLOBAL_STATE_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_GLOBAL_STATE_HPP

#include "root4duckdb/index/root_index_build_status.hpp"
#include "root4duckdb/index/root_index_types.hpp"
#include "duckdb/function/table_function.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

struct BuildIndexGlobalState final : public GlobalTableFunctionState
{
    std::vector<RootIndexBuildStatus> statuses;
    std::atomic<IndexBuildPhase> phase{IndexBuildPhase::PREPARING};
    std::atomic<idx_t> total_files{0};
    std::atomic<idx_t> inspected_files{0};
    std::atomic<idx_t> indexed_files{0};
    std::atomic<idx_t> phase_current{0};
    std::atomic<idx_t> phase_total{0};
    std::atomic<int64_t> progress_report_after_ms{0};
    bool log_progress = false;
    idx_t offset = 0;
    bool built = false;
    std::string snapshot_id;
    std::string snapshot_dir;
    uint32_t requested_threads = 0;
    uint32_t effective_threads = 1;
    bool published = false;
    std::string publish_mode = "none";
    std::string chunk_id;
    std::string manifest_fingerprint;
    std::string dictionary_fingerprint;

    idx_t MaxThreads() const override;
    void SetPhase(IndexBuildPhase next, idx_t total = 0);
    void SetPhaseProgress(idx_t current);
    void ReportProgress(bool phase_changed = false);
    double Progress() const;
};

} // namespace duckdb::rootlake

#endif
