#include "root4duckdb/dataset/root_dataset_scan_explain.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/core/root_text.hpp"
#include "root4duckdb/serialized/root_reader_mode.hpp"

#include <algorithm>
#include <limits>

namespace duckdb::rootlake
{

InsertionOrderPreservingMap<string> DatasetScanExplain::Bound(TableFunctionToStringInput& input) const
{
    InsertionOrderPreservingMap<string> result;
    if (!input.bind_data)
    {
        return result;
    }
    const auto& bind = input.bind_data->Cast<DatasetBindData>();
    result["Logical Path"] = bind.logical_path;
    result["Value Type"] = bind.value_type.ToString();
    result["Index Columns"] = bind.index_names.empty() ? "none" : JoinStrings(bind.index_names, ", ");
    result["Metadata Source"] = bind.sources.sql_tables ? "SQL/Iceberg relations" : bind.catalog_path;
    if (!bind.sources.snapshot_id.empty())
    {
        result["Snapshot"] = bind.sources.snapshot_id;
    }
    result["Filter Pushdown"] = "zonemap + optional Bloom + exact in-scan evaluation";
    result["Projection Pushdown"] = "enabled";
    result["ROOT Decode Mode"] = RootReaderModeName(bind.root_access.reader_mode);
    result["Serialized Validation Entries"] = std::to_string(bind.root_access.validation_entries);
    result["Path Predicate Indexes"] = std::to_string(bind.path_predicates.size());
    result["Explicit Entry Selections"] = std::to_string(bind.entry_selection.size());
    result["Estimated Rows"] = std::to_string(bind.estimated_cardinality);
    result["ROOT Tree Cache Policy"] = "sequential cache / planned basket prefetch";
    if (bind.row_limit != std::numeric_limits<uint64_t>::max())
    {
        result["Row Limit"] = std::to_string(bind.row_limit);
    }
    return result;
}

InsertionOrderPreservingMap<string> DatasetScanExplain::Running(TableFunctionGetMetricsInput& input) const
{
    InsertionOrderPreservingMap<string> result;
    if (input.bind_data)
    {
        const auto& bind = input.bind_data->Cast<DatasetBindData>();
        result["Logical Path"] = bind.logical_path;
        result["Value Type"] = bind.value_type.ToString();
        result["Index Columns"] = bind.index_names.empty() ? "none" : JoinStrings(bind.index_names, ", ");
        result["Metadata Source"] = bind.sources.sql_tables ? "SQL/Iceberg relations" : bind.catalog_path;
        result["ROOT Decode Mode"] = RootReaderModeName(bind.root_access.reader_mode);
        if (!bind.sources.snapshot_id.empty())
        {
            result["Snapshot"] = bind.sources.snapshot_id;
        }
        result["Path Predicate Indexes"] = std::to_string(bind.path_predicates.size());
        result["Estimated Rows"] = std::to_string(bind.estimated_cardinality);
        result["ROOT Tree Cache Policy"] = "sequential cache / planned basket prefetch";
    }
    if (!input.global_state)
    {
        return result;
    }
    const auto& global = input.global_state->Cast<DatasetGlobalState>();
    result["Predicate Index Baskets"] = std::to_string(global.predicate_index_baskets);
    result["Predicate Candidate Intervals"] = std::to_string(global.predicate_candidate_intervals);
    result["Predicate Intersections"] = std::to_string(global.predicate_intersections);
    result["Planning Time (us)"] = std::to_string(global.planning_time_us);
    result["Planner Arena Bytes"] = std::to_string(global.planner_allocator.AllocationSize());
    result["Bloom Metadata Bytes"] = std::to_string(global.bloom_metadata_bytes);
    result["Catalog ROOT Files"] = std::to_string(global.catalog_files);
    result["Selected ROOT Files"] = std::to_string(global.planned_files);
    result["Skipped ROOT Files"] = std::to_string(global.skipped_files);
    result["Catalog Baskets"] = std::to_string(global.catalog_baskets);
    result["Selected Baskets"] = std::to_string(global.planned_baskets);
    result["Skipped Baskets"] = std::to_string(global.skipped_baskets);
    result["Worker Limit"] = std::to_string(global.worker_limit);
    result["Stop Requested"] = global.stop_requested.load() ? "true" : "false";
    result["Opened ROOT Files"] = std::to_string(global.opened_files.load());
    result["Reused Open Files"] = std::to_string(global.reused_open_files.load());
    result["ROOT Prefetch Planned Baskets"] = std::to_string(global.prefetch_planned_baskets.load());
    result["Prefetch Hint Calls"] = std::to_string(global.prefetch_hint_calls.load());
    result["Prefetch Hint Rejections"] = std::to_string(global.prefetch_hint_rejections.load());
    result["Prefetch Hint Bytes"] = std::to_string(global.prefetch_hint_bytes.load());
    result["GetEntry Calls"] = std::to_string(global.get_entry_calls.load());
    result["Serialized Entry Calls"] = std::to_string(global.serialized_entry_calls.load());
    result["Serialized Page Calls"] = std::to_string(global.serialized_page_calls.load());
    result["Serialized Values"] = std::to_string(global.serialized_values.load());
    result["Serialized Baskets"] = std::to_string(global.serialized_baskets.load());
    result["Section Reads"] = std::to_string(global.serialized_section_reads.load());
    result["Serialized Basket Bytes"] = std::to_string(global.serialized_compressed_bytes.load());
    result["Serialized Entry Bytes"] = std::to_string(global.serialized_entry_bytes.load());
    result["Nested Fixed Direct Entries"] = std::to_string(global.nested_fixed_direct_entries.load());
    result["Nested Fixed Scratch Entries"] = std::to_string(global.nested_fixed_scratch_entries.load());
    result["Projected ROOT Files"] = std::to_string(global.projected_files.load());
    result["Object Fallback Files"] = std::to_string(global.fallback_files.load());
    result["Coalesced Read Tasks"] = std::to_string(global.tasks.size());
    result["File-affinity Groups"] = std::to_string(global.task_groups.size());
    result["ROOT Cache Enabled Files"] = std::to_string(global.tree_cache_enabled_files);
    result["ROOT Cache Disabled Files"] = std::to_string(global.tree_cache_disabled_files);
    result["Selected Basket Bytes"] = std::to_string(global.planned_compressed_bytes);
    result["Scheduled Range Bytes"] = std::to_string(global.scheduled_read_bytes);
    result["Indexed Values in Tasks"] = std::to_string(global.planned_values);
    if (global.local_entry_range.entries)
    {
        result["ROOT SQL Entry Intervals"] = std::to_string(global.local_entry_range.entries->size());
    }
    if (global.event_intervals)
    {
        result["ROOT SQL Event Intervals"] = std::to_string(global.event_intervals->size());
    }
    result["Skipped ROOT Entries"] = std::to_string(global.skipped_entries.load());
    result["Metadata-only Rows"] = std::to_string(global.metadata_rows_emitted.load());
    if (global.metadata_count_only)
    {
        result["Metadata Cardinality"] = std::to_string(global.metadata_total_rows);
    }
    result["Planned Entries"] = std::to_string(global.planned_entries);
    result["Processed Entries"] = std::to_string(global.processed_entries.load());
    result["Decoded Values"] = std::to_string(global.decoded_values.load());
    result["Emitted Rows"] = std::to_string(global.emitted_rows.load());
    result["Structural Index Pushdown"] = global.structural_selection_active ? "true" : "false";
    result["Graph Coordinate Selection"] = global.graph_coordinates ? "true" : "false";
    result["Reader Timing Enabled"] = global.reader_timing_enabled ? "true" : "false";
    if (global.reader_timing_enabled)
    {
        const auto ms = [](uint64_t ns) { return std::to_string(static_cast<double>(ns) / 1e6); };
        const auto scan_wall = global.reader_scan_timing.wall_ns.load();
        const auto scan_cpu = global.reader_scan_timing.cpu_ns.load();
        const auto task_wall = global.reader_task_timing.wall_ns.load();
        const auto decode_wall = global.reader_decode_timing.wall_ns.load();
        const auto task_cpu = global.reader_task_timing.cpu_ns.load();
        const auto decode_cpu = global.reader_decode_timing.cpu_ns.load();
        const auto remaining = scan_wall > task_wall + decode_wall ? scan_wall - task_wall - decode_wall : 0;
        const auto remaining_cpu = scan_cpu > task_cpu + decode_cpu ? scan_cpu - task_cpu - decode_cpu : 0;
        result["Reader Scan Wall Sum (ms)"] = ms(scan_wall);
        result["Reader Scan CPU Sum (ms)"] = ms(scan_cpu);
        result["Reader Scan Non-CPU Sum (ms)"] = ms(scan_wall > scan_cpu ? scan_wall - scan_cpu : 0);
        result["Reader Task/Prefetch Wall Sum (ms)"] = ms(task_wall);
        result["Reader Task/Prefetch CPU Sum (ms)"] = ms(task_cpu);
        result["Reader File Open Wall Sum (ms)"] = ms(global.reader_open_timing.wall_ns.load());
        result["Reader File Open CPU Sum (ms)"] = ms(global.reader_open_timing.cpu_ns.load());
        result["Reader Read/Decode Wall Sum (ms)"] = ms(decode_wall);
        result["Reader Read/Decode CPU Sum (ms)"] = ms(decode_cpu);
        result["Reader Read/Decode Non-CPU Sum (ms)"] = ms(decode_wall > decode_cpu ? decode_wall - decode_cpu : 0);
        result["Reader Filter/Emit Wall Sum (ms)"] = ms(global.reader_filter_emit_timing.wall_ns.load());
        result["Reader Filter/Emit CPU Sum (ms)"] = ms(global.reader_filter_emit_timing.cpu_ns.load());
        const auto emit_wall = global.reader_filter_emit_timing.wall_ns.load();
        const auto emit_cpu = global.reader_filter_emit_timing.cpu_ns.load();
        result["Reader Other Wall Sum (ms)"] = ms(remaining > emit_wall ? remaining - emit_wall : 0);
        result["Reader Other CPU Sum (ms)"] = ms(remaining_cpu > emit_cpu ? remaining_cpu - emit_cpu : 0);
    }
    return result;
}


} // namespace duckdb::rootlake
