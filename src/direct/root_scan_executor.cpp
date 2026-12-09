#include "root4duckdb/direct/root_scan_executor.hpp"
#include "root4duckdb/direct/root_scan_cache.hpp"
#include "root4duckdb/direct/root_scan_entry.hpp"
#include "root4duckdb/direct/root_scan_special_modes.hpp"
#include "root4duckdb/direct/root_scan_cached_mode.hpp"
#include "root4duckdb/direct/root_scan_primitive_tree_mode.hpp"
#include "root4duckdb/direct/root_scan_file_manager.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"

#include <algorithm>

namespace duckdb::rootlake::direct
{

namespace
{

template <class Handler>
void RunFileLoop(ClientContext& context, RootScanFileManager& manager, const RootScanBindData& bind,
                 RootScanGlobalState& global, RootScanLocalState& local, DataChunk& output, Handler&& handler)
{
    while (true)
    {
        context.InterruptCheck();
        if (global.file_scheduler && !manager.EnsureReady(bind, global, local))
        {
            execution::ReportEntryProgress(global);
            output.SetCardinalityUnsafe(0);
            return;
        }
        handler();
        execution::FlushEntryProgress(global, local);
        if (output.size() > 0)
        {
            if (global.file_scheduler)
            {
                global.file_scheduler->RecordFirstRow();
            }
            return;
        }
        if (!global.file_scheduler)
        {
            return;
        }
    }
}

} // namespace

void RootScanExecutor::Execute(ClientContext& context, TableFunctionInput& data_p, DataChunk& output)
{
    RootScanFileManager file_manager;
    context.InterruptCheck();
    auto& bind_data = data_p.bind_data->Cast<RootScanBindData>();
    auto& gstate = data_p.global_state->Cast<RootScanGlobalState>();
    auto& lstate = data_p.local_state->Cast<RootScanLocalState>();
    rootlake::RootAtomicTimingScope scan_timing(gstate.reader_scan_timing, gstate.reader_timing_enabled);
    if (bind_data.IsEmptyMode())
    {
        output.SetCardinalityUnsafe(0);
        return;
    }
    if (gstate.entry_range_impossible)
    {
        output.SetCardinalityUnsafe(0);
        return;
    }
    if (bind_data.IsHistogramMode())
    {
        execution::ProcessHistogramMode(context, bind_data, gstate, lstate, output);
        return;
    }
    if (bind_data.IsBrowseMode())
    {
        execution::ProcessBrowseMode(context, bind_data, gstate, lstate, output);
        return;
    }
    if (bind_data.IsPrimitiveTreeMode())
    {
        RunFileLoop(context, file_manager, bind_data, gstate, lstate, output, [&]
        {
            execution::ProcessPrimitiveTree(context, bind_data, gstate, lstate, output);
        });
        return;
    }
    RunFileLoop(context, file_manager, bind_data, gstate, lstate, output, [&]
    {
        idx_t out_count = 0;
        while (out_count < STANDARD_VECTOR_SIZE)
        {
            context.InterruptCheck();
            if (lstate.local_current_row - lstate.progress_reported_row >= 1024)
            {
                execution::FlushEntryProgress(gstate, lstate);
            }
            if (lstate.has_cached_entry)
            {
                execution::ProcessCachedEntry(context, bind_data, gstate, lstate, output, out_count);
            }
            else
            {
                if (lstate.local_current_row >= lstate.local_end_row)
                {
                    if (gstate.file_scheduler)
                    {
                        break;
                    }
                    if (!execution::ClaimEntryBatch(gstate, lstate))
                    {
                        break;
                    }
                }
                const CacheResult res = execution::ReadAndCacheEntry(context, bind_data, gstate, lstate);
                if (res == CacheResult::CONTINUE_LOOP)
                {
                    continue;
                }
                if (res == CacheResult::BREAK_LOOP)
                {
                    lstate.local_current_row = lstate.local_end_row;
                    continue;
                }
            }
        }
        output.SetCardinalityUnsafe(out_count);
    });
}

double RootScanExecutor::Progress(const GlobalTableFunctionState* state)
{
    if (!state)
    {
        return 0.0;
    }
    const auto& global = state->Cast<RootScanGlobalState>();
    if (global.entry_range_impossible)
    {
        return 100.0;
    }
    if (global.file_scheduler)
    {
        return global.file_scheduler->Progress();
    }
    if (!global.entry_progress)
    {
        return -1.0;
    }
    const auto advanced = global.progress_entries_advanced.load(std::memory_order_relaxed);
    return global.scheduled_rows == 0 ? 100.0 :
        100.0 * static_cast<double>(std::min(advanced, global.scheduled_rows)) /
        static_cast<double>(global.scheduled_rows);
}

} // namespace duckdb::rootlake::direct
