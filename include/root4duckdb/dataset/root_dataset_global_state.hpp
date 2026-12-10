#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_GLOBAL_STATE_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_GLOBAL_STATE_HPP

#include "root4duckdb/dataset/root_dataset_scan_types.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "duckdb/common/arena_containers/arena_vector.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/planner/table_filter_set.hpp"
#include "duckdb/storage/arena_allocator.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb::rootlake
{

using DatasetTimingStage = RootAtomicTimingStage;
using DatasetTimingScope = RootAtomicTimingScope;

struct DatasetGlobalState final : public GlobalTableFunctionState
{
    explicit DatasetGlobalState(Allocator& allocator);

    ArenaAllocator planner_allocator;
    std::vector<RootFilePlan> file_plans;
    unsafe_arena_vector<RootBasketTask> tasks;
    unsafe_arena_vector<RootFileTaskGroup> task_groups;
    std::atomic<idx_t> next_group{0};
    vector<column_t> scan_column_ids;
    vector<column_t> output_column_ids;
    unique_ptr<TableFilterSet> filters;
    std::vector<RootFilterBinding> entry_filters;
    std::vector<RootFilterBinding> element_filters;
    std::vector<RootMultiColumnFilterBinding> multi_column_filters;
    bool structural_selection_active = false;
    std::shared_ptr<const RootEntryCoordinateSelection> graph_coordinates;
    uint64_t planned_compressed_bytes = 0;
    uint64_t scheduled_read_bytes = 0;
    uint64_t planned_values = 0;
    uint64_t planned_entries = 0;
    uint64_t planned_baskets = 0;
    uint64_t catalog_files = 0;
    uint64_t planned_files = 0;
    uint64_t skipped_files = 0;
    uint64_t catalog_baskets = 0;
    uint64_t skipped_baskets = 0;
    uint64_t tree_cache_enabled_files = 0;
    uint64_t tree_cache_disabled_files = 0;
    idx_t worker_limit = 1;
    std::atomic<idx_t> completed_tasks{0};
    std::atomic<uint64_t> opened_files{0};
    std::atomic<uint64_t> reused_open_files{0};
    std::atomic<uint64_t> prefetch_planned_baskets{0};
    std::atomic<uint64_t> prefetch_hint_calls{0};
    std::atomic<uint64_t> prefetch_hint_rejections{0};
    std::atomic<uint64_t> prefetch_hint_bytes{0};
    std::atomic<uint64_t> get_entry_calls{0};
    std::atomic<uint64_t> serialized_entry_calls{0};
    std::atomic<uint64_t> serialized_page_calls{0};
    std::atomic<uint64_t> serialized_values{0};
    std::atomic<uint64_t> serialized_baskets{0};
    std::atomic<uint64_t> serialized_section_reads{0};
    std::atomic<uint64_t> serialized_compressed_bytes{0};
    std::atomic<uint64_t> serialized_entry_bytes{0};
    std::atomic<uint64_t> nested_fixed_direct_entries{0};
    std::atomic<uint64_t> nested_fixed_scratch_entries{0};
    std::atomic<uint64_t> projected_files{0};
    std::atomic<uint64_t> fallback_files{0};
    std::atomic<uint64_t> decoded_values{0};
    std::atomic<uint64_t> processed_entries{0};
    bool report_scan_progress = false;
    bool log_scan_progress = false;
    std::string progress_path;
    std::chrono::steady_clock::time_point progress_started;
    std::atomic<int64_t> progress_report_after_ms{0};
    std::atomic<uint64_t> emitted_rows{0};
    uint64_t row_limit = std::numeric_limits<uint64_t>::max();
    std::atomic<bool> stop_requested{false};
    RootUnsignedFilterRange local_entry_range;
    std::optional<std::vector<EntryInterval>> event_intervals;
    bool has_event_range = false;
    bool event_range_impossible = false;
    uint64_t event_lower = 0;
    uint64_t event_upper = std::numeric_limits<uint64_t>::max();
    std::atomic<uint64_t> skipped_entries{0};
    bool metadata_count_only = false;
    std::atomic<uint64_t> metadata_rows_emitted{0};
    std::unordered_map<std::string, std::vector<EntryInterval>> candidate_intervals;
    uint64_t predicate_index_baskets = 0;
    uint64_t predicate_candidate_intervals = 0;
    uint64_t predicate_intersections = 0;
    uint64_t bloom_metadata_bytes = 0;
    uint64_t planning_time_us = 0;
    bool reader_timing_enabled = RootDiagnosticEnabled("ROOT4DUCKDB_READER_TIMING");
    DatasetTimingStage reader_scan_timing;
    DatasetTimingStage reader_task_timing;
    DatasetTimingStage reader_open_timing;
    DatasetTimingStage reader_decode_timing;
    DatasetTimingStage reader_filter_emit_timing;
    uint64_t metadata_total_rows = 0;

    idx_t MaxThreads() const override;
};

} // namespace duckdb::rootlake

#endif
