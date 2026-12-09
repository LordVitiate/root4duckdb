#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_GLOBAL_STATE_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_GLOBAL_STATE_HPP

#include "root4duckdb/direct/root_scan_types.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/direct/root_entry_scheduler.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/planner/table_filter_set.hpp"

#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <vector>

namespace duckdb::rootlake
{
class RootDirectFileScheduler;
}

namespace duckdb::rootlake::direct
{

struct RootScanGlobalState : public GlobalTableFunctionState
{
    RootScanGlobalState();
    ~RootScanGlobalState() override;
    uint64_t next_row = 0;
    uint64_t total_rows = 0;
    uint64_t scheduled_rows = 0;
    size_t browse_offset = 0;
    std::mutex coordination_mutex;
    unique_ptr<TableFilterSet> filters;
    std::vector<RootScanFilterBinding> entry_filters;
    std::vector<RootScanFilterBinding> element_filters;
    std::vector<idx_t> scan_column_ids;
    std::vector<idx_t> output_column_ids;
    std::atomic<uint64_t> entry_selection_skipped{0};
    std::atomic<uint64_t> progress_entries_advanced{0};
    std::atomic<int64_t> progress_report_after_ms{0};
    bool entry_progress = false;
    bool log_scan_progress = false;
    uint64_t progress_total_files = 0;
    std::atomic<uint64_t> prefetch_planned_baskets{0};
    std::atomic<uint64_t> prefetch_hint_baskets{0};
    std::atomic<uint64_t> prefetch_hint_bytes{0};
    std::atomic<uint64_t> scalar_element_filter_rows{0};
    std::atomic<uint64_t> numeric_materialized_rows{0};
    std::atomic<uint64_t> serialized_entries{0};
    std::atomic<uint64_t> serialized_page_calls{0};
    std::atomic<uint64_t> serialized_multi_column_pages{0};
    std::atomic<uint64_t> serialized_values{0};
    std::atomic<uint64_t> serialized_baskets{0};
    std::atomic<uint64_t> serialized_compressed_bytes{0};
    std::atomic<uint64_t> serialized_entry_bytes{0};
    std::atomic<uint64_t> nested_fixed_direct_entries{0};
    std::atomic<uint64_t> nested_fixed_scratch_entries{0};
    std::atomic<uint64_t> object_validation_entries{0};
    std::atomic<uint64_t> object_fallback_entries{0};
    std::atomic<uint64_t> serialized_exact_bindings{0};
    std::atomic<uint64_t> serialized_ancestor_bindings{0};
    std::atomic<uint64_t> serialized_proxy_bindings{0};
    std::atomic<uint64_t> serialized_object_bindings{0};
    bool reader_timing_enabled = rootlake::RootDiagnosticEnabled("ROOT4DUCKDB_READER_TIMING");
    rootlake::RootAtomicTimingStage reader_scan_timing;
    rootlake::RootAtomicTimingStage reader_full_timing;
    rootlake::RootAtomicTimingStage reader_predicate_timing;
    rootlake::RootAtomicTimingStage reader_filter_timing;
    rootlake::RootAtomicTimingStage reader_selected_timing;
    rootlake::RootAtomicTimingStage reader_materialize_timing;
    rootlake::RootAtomicTimingStage reader_compact_timing;
    rootlake::RootAtomicTimingStage reader_emit_timing;
    rootlake::RootAtomicTimingStage reader_basket_load_timing;
    unique_ptr<rootlake::RootDirectFileScheduler> file_scheduler;
    std::optional<std::vector<EntryInterval>> entry_intervals;
    uint64_t entry_lower = 0;
    uint64_t entry_upper = std::numeric_limits<uint64_t>::max();
    uint64_t source_lower = 0;
    uint64_t source_upper = std::numeric_limits<uint64_t>::max();
    bool entry_range_impossible = false;
    idx_t worker_limit = 1;
    uint64_t entry_batch_size = RootEntryScheduler::DEFAULT_BATCH_SIZE;
    bool force_single_thread = false;

    idx_t MaxThreads() const override;
};

} // namespace duckdb::rootlake::direct

#endif
