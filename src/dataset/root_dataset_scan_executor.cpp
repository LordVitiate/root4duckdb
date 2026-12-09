#include "root4duckdb/dataset/root_dataset_scan_executor.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_local_state.hpp"
#include "root4duckdb/dataset/root_dataset_execution.hpp"
#include "root4duckdb/dataset/root_dataset_filters.hpp"
#include "root4duckdb/dataset/root_path_predicates.hpp"
#include "root4duckdb/dataset/root_dataset_materialization.hpp"
#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>

namespace duckdb::rootlake
{

void DatasetScanExecutor::Scan(ClientContext& context, TableFunctionInput& input, DataChunk& output)
{
    auto& bind = input.bind_data->Cast<DatasetBindData>();
    auto& global = input.global_state->Cast<DatasetGlobalState>();
    auto& local = input.local_state->Cast<DatasetLocalState>();
    DatasetTimingScope timing(global.reader_scan_timing, global.reader_timing_enabled);
    idx_t output_count = 0;
    const auto debug_event = RootDiagnosticEventFk();
    // Unfiltered COUNT(*) can use exact basket cardinalities without ROOT reads.
    if (global.metadata_count_only)
    {
        const auto already_emitted = global.metadata_rows_emitted.load(std::memory_order_relaxed);
        if (already_emitted < global.metadata_total_rows)
        {
            const auto wanted = static_cast<idx_t>(
                std::min<uint64_t>(STANDARD_VECTOR_SIZE, global.metadata_total_rows - already_emitted));
            const auto emit_count = dataset_materialization::ReserveOutputRows(global, wanted);
            if (!output.data.empty())
            {
                auto& dummy = output.data[0];
                for (idx_t row = 0; row < emit_count; ++row)
                {
                    FlatVector::ValidityMutable(dummy).SetInvalid(row);
                }
            }
            output_count = emit_count;
            global.metadata_rows_emitted.fetch_add(emit_count, std::memory_order_relaxed);
        }
        output.SetCardinalityUnsafe(output_count);
        if (global.report_scan_progress) dataset_execution::ReportProgress(global);
        return;
    }
    if (global.row_limit == 0 || global.stop_requested.load(std::memory_order_relaxed))
    {
        output.SetCardinalityUnsafe(0);
        if (global.report_scan_progress) dataset_execution::ReportProgress(global);
        return;
    }
    const bool typed_transport = RequiresTypedDatasetValue(bind.value_type);
    while (output_count < STANDARD_VECTOR_SIZE && !global.stop_requested.load(std::memory_order_relaxed))
    {
        if (!local.has_task)
        {
            if (!dataset_execution::ClaimTask(bind, global, local))
            {
                break;
            }
        }
        const idx_t available = local.typed_values.size();
        if (local.value_offset >= available)
        {
            if (!dataset_execution::LoadNextEntry(context, bind, local, global))
            {
                dataset_execution::FlushReadCounters(local, global);
                local.has_task = false;
                global.completed_tasks.fetch_add(1, std::memory_order_acq_rel);
                continue;
            }
        }
        const idx_t loaded = local.typed_values.size();
        DatasetTimingScope filter_emit_timing(global.reader_filter_emit_timing, global.reader_timing_enabled);
        local.typed_values.Visit([&](const auto& native)
        {
            while (local.value_offset < loaded && output_count < STANDARD_VECTOR_SIZE)
            {
                const auto value_index = local.value_offset++;
                const idx_t index_count = bind.index_names.size();
                const int32_t* indices = index_count ? local.flat_indices.data() + value_index * index_count : nullptr;
                const auto decoded = MakeRootPrimitive(native[value_index]);
                const auto numeric_value = typed_transport ? decoded : RootPrimitiveValue::Floating(decoded.AsDouble());
                if (!PassesDatasetRowFilters(context, local, bind, global, local.value_event_fk, numeric_value,
                                             indices, index_count))
                {
                    continue;
                }
                dataset_materialization::EmitProjectedRow(bind, global, output, output_count++, local.value_event_fk,
                                                           local.value_source_id, local.value_entry_id, numeric_value,
                                                           indices, index_count);
                if (debug_event && local.value_event_fk == *debug_event && local.debug_output_chunks < 3 &&
                    output_count <= 12)
                {
                    std::fprintf(stderr, "[ROOT4DUCKDB][JOIN_DEBUG] tid=%llu path=%s stage=emit_key "
                                 "event_fk=%llu source_id=%s entry_id=%llu output_row=%llu idx0=%d idx1=%d\n",
                                 static_cast<unsigned long long>(RootDiagnosticTid()), bind.logical_path.c_str(),
                                 static_cast<unsigned long long>(local.value_event_fk), local.value_source_id.c_str(),
                                 static_cast<unsigned long long>(local.value_entry_id),
                                 static_cast<unsigned long long>(output_count - 1),
                                 index_count ? indices[0] : -1, index_count > 1 ? indices[1] : -1);
                }
            }
        });
    }
    dataset_execution::FlushReadCounters(local, global);
    output_count = dataset_materialization::ReserveOutputRows(global, output_count);
    if (debug_event && local.value_event_fk == *debug_event && output_count && local.debug_output_chunks < 3)
    {
        ++local.debug_output_chunks;
        std::string projected_ids;
        for (const auto id : global.output_column_ids)
        {
            if (!projected_ids.empty())
            {
                projected_ids += ",";
            }
            projected_ids += std::to_string(id);
        }
        std::fprintf(stderr, "[ROOT4DUCKDB][JOIN_DEBUG] tid=%llu path=%s stage=scan_output event_fk=%llu "
                     "entry=%llu file_id=%s chunk_rows=%llu projected_ids=%s\n",
                     static_cast<unsigned long long>(RootDiagnosticTid()), bind.logical_path.c_str(),
                     static_cast<unsigned long long>(*debug_event),
                     static_cast<unsigned long long>(local.value_entry_id),
                     local.value_source_id.c_str(), static_cast<unsigned long long>(output_count),
                     projected_ids.c_str());
    }
    output.SetCardinalityUnsafe(output_count);
    if (global.report_scan_progress)
    {
        dataset_execution::ReportProgress(global);
    }
}
double DatasetScanExecutor::Progress(const GlobalTableFunctionState* state)
{
    return state ? dataset_execution::ScanProgress(state->Cast<DatasetGlobalState>()) : 0.0;
}

} // namespace duckdb::rootlake
