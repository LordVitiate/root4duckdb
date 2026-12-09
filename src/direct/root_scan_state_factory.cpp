#include "root4duckdb/direct/root_scan_state_factory.hpp"
#include "root4duckdb/direct/root_scan_file_manager.hpp"
#include "root4duckdb/core/root_runtime_settings.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "duckdb/common/exception.hpp"

#include <algorithm>
#include <limits>
#include <cstdlib>
#include <cstring>
#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_scan_local_state.hpp"

namespace duckdb::rootlake::direct
{

unique_ptr<GlobalTableFunctionState> RootScanStateFactory::CreateGlobal(ClientContext& context,
                                                                        TableFunctionInitInput& input) const
{
    auto& bind_data = input.bind_data->Cast<RootScanBindData>();
    auto global_state = make_uniq<RootScanGlobalState>();
    global_state->browse_offset = 0;
    global_state->force_single_thread = bind_data.IsHistogramMode();
    global_state->entry_progress = bind_data.IsSemanticMode() || bind_data.IsPrimitiveTreeMode();
    global_state->progress_total_files = bind_data.root_paths.size();
    const auto* progress_mode = std::getenv("ROOT4DUCKDB_SCAN_PROGRESS");
    global_state->log_scan_progress = global_state->entry_progress && progress_mode &&
                                      std::strcmp(progress_mode, "log") == 0;
    if (input.filters)
    {
        if (input.filters->HasMultiColumnFilters())
        {
            throw NotImplementedException("ROOT4DuckDB does not yet support DuckDB 2.0 multi-column filter pushdown");
        }
        global_state->filters = input.filters->Copy();
    }
    global_state->scan_column_ids = input.column_ids;
    if (global_state->filters)
    {
        rootlake::PartitionRootRowFilters(
            *global_state->filters, global_state->scan_column_ids,
            [&](idx_t column_id)
            {
                return column_id == COLUMN_IDENTIFIER_ROW_ID || column_id == bind_data.source_id_column ||
                       column_id == bind_data.source_path_column ||
                       (column_id < bind_data.columns.size() && bind_data.columns[column_id].name == "entry_id" &&
                        bind_data.columns[column_id].levels.empty());
            },
            global_state->entry_filters, global_state->element_filters);
    }
    if (input.projection_ids.empty())
    {
        global_state->output_column_ids = input.column_ids;
    }
    else
    {
        global_state->output_column_ids.reserve(input.projection_ids.size());
        for (const auto projection_id : input.projection_ids)
        {
            if (projection_id >= input.column_ids.size())
            {
                throw InternalException("Invalid read_root projection id");
            }
            global_state->output_column_ids.push_back(input.column_ids[projection_id]);
        }
    }
    global_state->total_rows = bind_data.total_rows;
    auto entry_range = bind_data.entry_pruning;
    RootUnsignedFilterRange source_range;
    if ((bind_data.IsSemanticMode() || bind_data.IsPrimitiveTreeMode()) && global_state->filters)
    {
        for (const auto& entry : *global_state->filters)
        {
            const auto position = entry.GetIndex().GetIndex();
            if (position >= global_state->scan_column_ids.size())
            {
                continue;
            }
            const auto column = global_state->scan_column_ids[position];
            if (column == bind_data.source_id_column && bind_data.IsMultiFile())
            {
                source_range = IntersectRootUnsignedRanges(source_range, ExtractRootUnsignedRange(entry.Filter()));
            }
            else if (column == 0 || column == COLUMN_IDENTIFIER_ROW_ID)
            {
                entry_range = IntersectRootUnsignedRanges(entry_range, ExtractRootUnsignedRange(entry.Filter()));
            }
        }
    }
    global_state->entry_intervals = std::move(entry_range.entries);
    global_state->entry_lower = entry_range.lower;
    global_state->entry_upper = entry_range.upper;
    global_state->source_lower = source_range.lower;
    global_state->source_upper = source_range.upper;
    global_state->entry_range_impossible = entry_range.impossible || source_range.impossible;
    global_state->next_row = 0;
    if (!bind_data.IsMultiFile())
    {
        if (global_state->entry_range_impossible)
        {
            global_state->next_row = global_state->total_rows;
        }
        else
        {
            global_state->next_row = std::min<uint64_t>(global_state->total_rows, entry_range.lower);
            if (entry_range.upper != std::numeric_limits<uint64_t>::max())
            {
                global_state->total_rows = std::min<uint64_t>(global_state->total_rows, entry_range.upper + 1);
            }
        }
    }
    global_state->scheduled_rows =
        global_state->total_rows >= global_state->next_row ? global_state->total_rows - global_state->next_row : 0;
    if (!bind_data.IsBrowseMode() && !bind_data.IsEmptyMode() && !bind_data.IsHistogramMode())
    {
        const idx_t work_units = bind_data.IsMultiFile()
                                     ? std::max<idx_t>(1, bind_data.root_paths.size())
                                     : std::max<idx_t>(1, global_state->scheduled_rows);
        const auto runtime = rootlake::RootRuntimeSettings::From(context);
        global_state->worker_limit = runtime.ResolveWorkers("direct", work_units, 0, 0, 0,
                                                             runtime.estimated_worker_bytes);
        if (!bind_data.IsMultiFile())
        {
            const auto batches = std::min<uint64_t>(global_state->scheduled_rows, 2 * global_state->worker_limit);
            const auto desired = batches == 0 ? RootEntryScheduler::DEFAULT_BATCH_SIZE
                                              : 1 + (global_state->scheduled_rows - 1) / batches;
            global_state->entry_batch_size = std::min<uint64_t>(RootEntryScheduler::DEFAULT_BATCH_SIZE,
                std::max<uint64_t>(RootEntryScheduler::MIN_BATCH_SIZE, desired));
            global_state->worker_limit = std::min(global_state->worker_limit,
                RootEntryScheduler::EstimateWorkUnits(global_state->scheduled_rows, global_state->entry_batch_size));
        }
        if (bind_data.IsMultiFile())
        {
            global_state->file_scheduler =
                make_uniq<rootlake::RootDirectFileScheduler>(bind_data.root_paths, global_state->worker_limit);
            global_state->file_scheduler->SetSourceRange(global_state->source_lower, global_state->source_upper);
        }
    }
    return global_state;
}

unique_ptr<LocalTableFunctionState> RootScanStateFactory::CreateLocal(TableFunctionInitInput& input,
                                                                      GlobalTableFunctionState* global_state_p) const
{
    auto& bind_data = input.bind_data->Cast<RootScanBindData>();
    auto& gstate = global_state_p->Cast<RootScanGlobalState>();
    auto local_state = make_uniq<RootScanLocalState>();
    for (const auto column_index : gstate.scan_column_ids)
    {
        if (column_index == COLUMN_IDENTIFIER_ROW_ID || column_index >= bind_data.columns.size())
        {
            continue;
        }
        const auto& column = bind_data.columns[column_index];
        if (!column.levels.empty() && !column.is_virtual_index && column.name != "entry_id")
        {
            if (!local_state->projected_relation_columns.empty() &&
                column.root_class_name !=
                    bind_data.columns[local_state->projected_relation_columns.front()].root_class_name)
            {
                throw InternalException(
                    "one semantic ROOT relation cannot contain columns from different root classes");
            }
            local_state->projected_relation_columns.push_back(column_index);
        }
    }
    if (!bind_data.IsEmptyMode() && !bind_data.IsBrowseMode() && !bind_data.IsHistogramMode() &&
        !bind_data.IsMultiFile())
    {
        RootScanFileManager().Open(bind_data, gstate, *local_state, bind_data.root_path, false);
    }
    return local_state;
}

} // namespace duckdb::rootlake::direct
