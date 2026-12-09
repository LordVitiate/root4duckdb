#include "root4duckdb/direct/root_scan_explain.hpp"
#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_direct_scheduler.hpp"
#include "root4duckdb/serialized/root_reader_mode.hpp"

#include <limits>

namespace duckdb::rootlake::direct
{

InsertionOrderPreservingMap<string> RootScanExplain::Bound(TableFunctionToStringInput& input) const
{
    InsertionOrderPreservingMap<string> result;
    if (!input.bind_data)
    {
        return result;
    }
    const auto& bind = input.bind_data->Cast<RootScanBindData>();
    result["ROOT Input"] = bind.input_specification;
    result["ROOT Files"] = std::to_string(bind.root_paths.size());
    result["ROOT Representative"] = bind.root_path;
    result["ROOT Bind Open Time (us)"] = std::to_string(bind.bind_open_us);
    result["ROOT Decode Mode"] = rootlake::RootReaderModeName(bind.root_access.reader_mode);
    result["Serialized Validation Entries"] = std::to_string(bind.root_access.validation_entries);
    if (bind.entry_selection_active)
    {
        result["ROOT Entry Selection Sources"] = std::to_string(bind.entry_selection.size());
    }
    return result;
}

InsertionOrderPreservingMap<string> RootScanExplain::Running(TableFunctionGetMetricsInput& input) const
{
    InsertionOrderPreservingMap<string> result;
    if (input.bind_data)
    {
        const auto& bind = input.bind_data->Cast<RootScanBindData>();
        result["ROOT Decode Mode"] = rootlake::RootReaderModeName(bind.root_access.reader_mode);
        result["ROOT Input Files"] = std::to_string(bind.root_paths.size());
        result["ROOT Representative"] = bind.root_path;
        result["ROOT Bind Open Time (us)"] = std::to_string(bind.bind_open_us);
    }
    if (!input.global_state)
    {
        return result;
    }
    const auto& global = input.global_state->Cast<RootScanGlobalState>();
    // Report the admitted scan parallelism, not just DuckDB's SET threads.
    result["ROOT Worker Limit"] = std::to_string(global.MaxThreads());
    result["ROOT Entry Prune Begin"] = std::to_string(global.entry_lower);
    result["ROOT Entry Prune End"] = global.entry_upper == std::numeric_limits<uint64_t>::max()
                                         ? "unbounded"
                                         : std::to_string(global.entry_upper + 1);
    if (global.entry_intervals)
    {
        result["ROOT SQL Entry Intervals"] = std::to_string(global.entry_intervals->size());
    }
    result["ROOT Entries Advanced"] = std::to_string(global.progress_entries_advanced.load());
    result["ROOT Entry Selection Skipped"] = std::to_string(global.entry_selection_skipped.load());
    result["ROOT Prefetch Planned Baskets"] = std::to_string(global.prefetch_planned_baskets.load());
    result["ROOT Prefetch Hint Baskets"] = std::to_string(global.prefetch_hint_baskets.load());
    result["ROOT Prefetch Hint Bytes"] = std::to_string(global.prefetch_hint_bytes.load());
    result["Numeric Materialized Rows"] = std::to_string(global.numeric_materialized_rows.load());
    result["Scalar Element Filter Rows"] = std::to_string(global.scalar_element_filter_rows.load());
    result["Serialized Entry Calls"] = std::to_string(global.serialized_entries.load());
    result["Serialized Page Calls"] = std::to_string(global.serialized_page_calls.load());
    result["Serialized Multi-Column Pages"] = std::to_string(global.serialized_multi_column_pages.load());
    result["Serialized Values"] = std::to_string(global.serialized_values.load());
    result["Serialized Baskets"] = std::to_string(global.serialized_baskets.load());
    result["Serialized Basket Bytes"] = std::to_string(global.serialized_compressed_bytes.load());
    result["Serialized Entry Bytes"] = std::to_string(global.serialized_entry_bytes.load());
    result["Nested Fixed Direct Entries"] = std::to_string(global.nested_fixed_direct_entries.load());
    result["Nested Fixed Scratch Entries"] = std::to_string(global.nested_fixed_scratch_entries.load());
    result["Object Validation Entries"] = std::to_string(global.object_validation_entries.load());
    result["Object Fallback Entries"] = std::to_string(global.object_fallback_entries.load());
    result["Serialized Exact Bindings"] = std::to_string(global.serialized_exact_bindings.load());
    result["Serialized Ancestor Bindings"] = std::to_string(global.serialized_ancestor_bindings.load());
    result["Serialized Proxy Bindings"] = std::to_string(global.serialized_proxy_bindings.load());
    result["Serialized Object Bindings"] = std::to_string(global.serialized_object_bindings.load());
    result["Reader Timing Enabled"] = global.reader_timing_enabled ? "true" : "false";
    if (global.reader_timing_enabled)
    {
        const auto ms = [](uint64_t ns) { return std::to_string(static_cast<double>(ns) / 1e6); };
        const auto report = [&](const std::string& name, const rootlake::RootAtomicTimingStage& stage)
        {
            result[name + " Wall Sum (ms)"] = ms(stage.wall_ns.load());
            result[name + " CPU Sum (ms)"] = ms(stage.cpu_ns.load());
        };
        report("Reader Scan", global.reader_scan_timing);
        report("Reader Full Decode", global.reader_full_timing);
        report("Reader Predicate Decode", global.reader_predicate_timing);
        report("Reader Filter", global.reader_filter_timing);
        report("Reader Selected Decode", global.reader_selected_timing);
        report("Reader Materialize", global.reader_materialize_timing);
        report("Reader Compact", global.reader_compact_timing);
        report("Reader Emit", global.reader_emit_timing);
        report("Reader Basket Load", global.reader_basket_load_timing);
    }
    if (global.file_scheduler)
    {
        result["ROOT Opened Files"] = std::to_string(global.file_scheduler->OpenedFiles());
        result["ROOT Completed Files"] = std::to_string(global.file_scheduler->CompletedFiles());
        result["ROOT Completed File Read Calls"] = std::to_string(global.file_scheduler->PhysicalReadCalls());
        result["ROOT Completed File Read Bytes"] = std::to_string(global.file_scheduler->PhysicalReadBytes());
        result["ROOT Skipped Files"] = std::to_string(global.file_scheduler->SkippedFiles());
        result["ROOT Unavailable Files"] = std::to_string(global.file_scheduler->UnavailableFiles());
        result["ROOT Failed Files"] = std::to_string(global.file_scheduler->FailedFiles());
        result["ROOT Retried Opens"] = std::to_string(global.file_scheduler->RetriedOpens());
        result["ROOT Open Time (us)"] = std::to_string(global.file_scheduler->OpenTimeUs());
        result["ROOT Schema Variants"] = std::to_string(global.file_scheduler->SchemaVariants());
        result["ROOT Schema Plan Reuses"] = std::to_string(global.file_scheduler->SchemaPlanReuses());
        result["ROOT Time To First Row (us)"] = std::to_string(global.file_scheduler->FirstRowUs());
        result["ROOT Slowest File"] = global.file_scheduler->SlowestFile();
        result["ROOT Slowest File Time (us)"] = std::to_string(global.file_scheduler->SlowestFileUs());
    }
    return result;
}

} // namespace duckdb::rootlake::direct
