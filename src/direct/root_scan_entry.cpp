#include "root4duckdb/direct/root_scan_entry.hpp"

#include "root4duckdb/direct/root_entry_scheduler.hpp"
#include "duckdb/common/exception.hpp"

#include <limits>
#include <chrono>
#include <cstdio>

namespace duckdb::rootlake::direct::execution
{

void ReportEntryProgress(RootScanGlobalState& global)
{
    if (!global.log_scan_progress)
    {
        return;
    }
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    auto next = global.progress_report_after_ms.load(std::memory_order_relaxed);
    const auto advanced = global.progress_entries_advanced.load(std::memory_order_relaxed);
    const bool complete = global.file_scheduler ? global.file_scheduler->Progress() >= 100.0
                                                : advanced >= global.scheduled_rows;
    const auto finished = std::numeric_limits<int64_t>::max();
    if (next == finished || (!complete && now < next) ||
        !global.progress_report_after_ms.compare_exchange_strong(next, complete ? finished : now + 5000))
    {
        return;
    }
    const auto skipped = global.entry_selection_skipped.load(std::memory_order_relaxed);
    if (global.file_scheduler)
    {
        const auto& scheduler = *global.file_scheduler;
        std::fprintf(stderr,
                     "[ROOT4DUCKDB][SCAN_PROGRESS] direct files=%llu/%llu skipped_files=%llu "
                     "advanced_entries=%llu skipped_entries=%llu failed_files=%llu unavailable_files=%llu\n",
                     static_cast<unsigned long long>(scheduler.CompletedFiles()),
                     static_cast<unsigned long long>(global.progress_total_files),
                     static_cast<unsigned long long>(scheduler.SkippedFiles()),
                     static_cast<unsigned long long>(advanced), static_cast<unsigned long long>(skipped),
                     static_cast<unsigned long long>(scheduler.FailedFiles()),
                     static_cast<unsigned long long>(scheduler.UnavailableFiles()));
    }
    else
    {
        std::fprintf(stderr, "[ROOT4DUCKDB][SCAN_PROGRESS] direct advanced_entries=%llu/%llu skipped_entries=%llu\n",
                     static_cast<unsigned long long>(advanced),
                     static_cast<unsigned long long>(global.scheduled_rows), static_cast<unsigned long long>(skipped));
    }
}

void FlushEntryProgress(RootScanGlobalState& global, RootScanLocalState& local)
{
    if (local.local_current_row > local.progress_reported_row)
    {
        global.progress_entries_advanced.fetch_add(local.local_current_row - local.progress_reported_row,
                                                    std::memory_order_relaxed);
        local.progress_reported_row = local.local_current_row;
    }
    ReportEntryProgress(global);
}

bool ClaimEntryBatch(RootScanGlobalState& global, RootScanLocalState& local)
{
    FlushEntryProgress(global, local);
    RootEntryScheduler scheduler(global.next_row, global.total_rows, global.coordination_mutex);
    const auto batch = scheduler.ClaimWork(global.entry_batch_size);
    if (!batch.HasWork())
    {
        return false;
    }
    local.local_current_row = batch.start;
    local.progress_reported_row = batch.start;
    local.local_end_row = batch.end;
    local.prefetch_started = false;
    return true;
}

bool AdvanceSelectedEntry(RootScanGlobalState& global, RootScanLocalState& local)
{
    const auto begin = local.local_current_row;
    const auto next = NextSelectedEntry(local.selected_entries,
                                        global.entry_intervals ? &*global.entry_intervals : nullptr,
                                        begin, local.local_end_row);
    if (next > begin)
    {
        global.entry_selection_skipped.fetch_add(next - begin, std::memory_order_relaxed);
        local.local_current_row = next;
    }
    return next < local.local_end_row;
}

int64_t CheckedRootEntryId(uint64_t entry)
{
    if (entry > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
    {
        throw InternalException("ROOT entry id exceeds the supported signed 64-bit range");
    }
    return static_cast<int64_t>(entry);
}

} // namespace duckdb::rootlake::direct::execution
