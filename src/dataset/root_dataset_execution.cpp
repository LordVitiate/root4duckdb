#include "root4duckdb/dataset/root_file_task_scheduler.hpp"
#include "root4duckdb/dataset/root_dataset_execution.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_local_state.hpp"
#include "root4duckdb/dataset/root_dataset_filters.hpp"
#include "root4duckdb/dataset/root_path_predicates.hpp"
#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"

#include "duckdb/common/progress_bar/display/terminal_progress_bar_display.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <cstdio>
#include <limits>
#include <unordered_map>
#include <utility>

namespace duckdb::rootlake
{

namespace
{
constexpr uint64_t DATASET_PROGRESS_BATCH_ENTRIES = 1024;
}
namespace dataset_execution
{

double ScanProgress(const DatasetGlobalState& global)
{
    if (global.row_limit == 0 || global.stop_requested.load(std::memory_order_relaxed))
    {
        return 100.0;
    }
    if (global.metadata_count_only)
    {
        const auto total = std::min(global.metadata_total_rows, global.row_limit);
        return total == 0 ? 100.0 : 100.0 * static_cast<double>(
            std::min(global.metadata_rows_emitted.load(std::memory_order_relaxed), total)) /
            static_cast<double>(total);
    }
    if (global.tasks.empty())
    {
        return 100.0;
    }
    const auto completed =
        std::min<idx_t>(global.completed_tasks.load(std::memory_order_acquire), global.tasks.size());
    if (completed == global.tasks.size())
    {
        return 100.0;
    }
    if (global.planned_entries == 0)
    {
        return 0.0;
    }
    const auto processed = global.processed_entries.load(std::memory_order_relaxed);
    const auto skipped = global.skipped_entries.load(std::memory_order_relaxed);
    const auto advanced = skipped > std::numeric_limits<uint64_t>::max() - processed
                              ? std::numeric_limits<uint64_t>::max()
                              : processed + skipped;
    return std::min(99.99, 100.0 * static_cast<double>(std::min(advanced, global.planned_entries)) /
                          static_cast<double>(global.planned_entries));
}

void ReportProgress(DatasetGlobalState& global)
{
    const auto time = std::chrono::steady_clock::now();
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
    const auto finished = std::numeric_limits<int64_t>::max();
    auto next = global.progress_report_after_ms.load(std::memory_order_relaxed);
    if (next == finished || (now < next && ScanProgress(global) < 100.0))
    {
        return;
    }
    static std::mutex display_mutex;
    const std::lock_guard<std::mutex> lock(display_mutex);
    next = global.progress_report_after_ms.load(std::memory_order_relaxed);
    const auto progress = ScanProgress(global);
    if (next == finished || (progress < 100.0 && now < next))
    {
        return;
    }
    global.progress_report_after_ms.store(progress >= 100.0 ? finished : now + 5000, std::memory_order_relaxed);
    if (!global.log_scan_progress)
    {
        const auto percentage = static_cast<int32_t>(progress);
        const auto bar = TerminalProgressBarDisplay::FormatProgressBar(ProgressBarDisplayInfo{}, percentage);
        const auto elapsed = std::chrono::duration<double>(time - global.progress_started).count();
        const auto complete = progress >= 100.0;
        const auto eta = TerminalProgressBarDisplay::FormatETA(
            complete ? elapsed : TerminalProgressBarDisplay::EstimateRemainingSeconds(progress, elapsed), complete);
        std::fprintf(stderr, "\rROOT scan %3d%% %s %s%s", percentage, bar.c_str(), eta.c_str(), complete ? "\n" : "");
        std::fflush(stderr);
        return;
    }
    if (global.metadata_count_only)
    {
        std::fprintf(stderr, "[ROOT4DUCKDB][SCAN_PROGRESS] path=%s progress=%.2f%% rows=%llu/%llu\n",
                     global.progress_path.c_str(), progress,
                     static_cast<unsigned long long>(global.metadata_rows_emitted.load(std::memory_order_relaxed)),
                     static_cast<unsigned long long>(std::min(global.metadata_total_rows, global.row_limit)));
        return;
    }
    std::fprintf(stderr, "[ROOT4DUCKDB][SCAN_PROGRESS] path=%s progress=%.2f%% "
                 "processed=%llu skipped=%llu planned=%llu tasks=%llu/%llu\n",
                 global.progress_path.c_str(), progress,
                 static_cast<unsigned long long>(global.processed_entries.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(global.skipped_entries.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(global.planned_entries),
                 static_cast<unsigned long long>(global.completed_tasks.load(std::memory_order_relaxed)),
                 static_cast<unsigned long long>(global.tasks.size()));
}

void FlushReadCounters(DatasetLocalState& local, DatasetGlobalState& global)
{
    const auto& counters = local.path_reader.SerializedCounters();
    const auto publish_delta = [](std::atomic<uint64_t>& total, uint64_t current, uint64_t& reported)
    {
        if (current > reported)
        {
            total.fetch_add(current - reported, std::memory_order_relaxed);
        }
        reported = current;
    };
    const auto publish_pending = [](std::atomic<uint64_t>& total, uint64_t& pending)
    {
        if (pending)
        {
            total.fetch_add(pending, std::memory_order_relaxed);
            pending = 0;
        }
    };
    publish_delta(global.serialized_baskets, counters.baskets, local.reported_serialized_baskets);
    publish_delta(global.serialized_section_reads, counters.section_reads, local.reported_serialized_section_reads);
    publish_delta(global.serialized_compressed_bytes, counters.compressed_bytes,
                  local.reported_serialized_compressed_bytes);
    publish_delta(global.serialized_entry_bytes, counters.serialized_bytes, local.reported_serialized_entry_bytes);
    publish_delta(global.nested_fixed_direct_entries, counters.nested_fixed_direct_entries,
                  local.reported_nested_fixed_direct);
    publish_delta(global.nested_fixed_scratch_entries, counters.nested_fixed_scratch_entries,
                  local.reported_nested_fixed_scratch);
    publish_pending(global.get_entry_calls, local.pending_get_entry_calls);
    publish_pending(global.serialized_entry_calls, local.pending_serialized_entry_calls);
    publish_pending(global.serialized_page_calls, local.pending_serialized_page_calls);
    publish_pending(global.serialized_values, local.pending_serialized_values);
    publish_pending(global.decoded_values, local.pending_decoded_values);
    publish_pending(global.processed_entries, local.progress_pending_entries);
    if (global.report_scan_progress)
    {
        ReportProgress(global);
    }
}

namespace
{

EntryInterval ClipTaskEntries(const DatasetGlobalState& global, const RootBasketTask& task)
{
    auto begin = task.entry_begin;
    auto end = task.entry_end;
    if (global.has_event_range)
    {
        const auto base = global.file_plans[task.file_plan_idx].event_base;
        if (end > std::numeric_limits<uint64_t>::max() - base)
        {
            throw IOException("Indexed ROOT event interval exceeds UINT64 range");
        }
        const auto first = std::max(base + begin, global.event_lower);
        const auto last = global.event_upper == std::numeric_limits<uint64_t>::max()
                              ? base + end : std::min(base + end, global.event_upper + 1);
        if (first >= last)
        {
            return {};
        }
        begin = first - base;
        end = last - base;
    }
    if (global.local_entry_range.known)
    {
        begin = std::max(begin, global.local_entry_range.lower);
        if (global.local_entry_range.upper != std::numeric_limits<uint64_t>::max())
        {
            end = std::min(end, global.local_entry_range.upper + 1);
        }
    }
    return begin < end ? EntryInterval{begin, end} : EntryInterval{};
}

void SyncPrefetchCounters(DatasetLocalState& local, DatasetGlobalState& global)
{
    const auto& queue = *local.planned_prefetch_queue;
    const auto planned = queue.PlannedBaskets();
    const auto baskets = queue.PrefetchedBaskets();
    const auto bytes = queue.PrefetchedBytes();
    if (planned != local.reported_prefetch_planned)
    {
        global.prefetch_planned_baskets.fetch_add(planned - local.reported_prefetch_planned,
                                                 std::memory_order_relaxed);
        local.reported_prefetch_planned = planned;
    }
    if (baskets != local.reported_prefetch_baskets)
    {
        global.prefetch_hint_calls.fetch_add(baskets - local.reported_prefetch_baskets,
                                             std::memory_order_relaxed);
        global.prefetch_hint_bytes.fetch_add(bytes - local.reported_prefetch_bytes, std::memory_order_relaxed);
        local.reported_prefetch_baskets = baskets;
        local.reported_prefetch_bytes = bytes;
    }
}

void StartDatasetPrefetch(DatasetLocalState& local, DatasetGlobalState& global, idx_t task_index)
{
    auto& queue = *local.planned_prefetch_queue;
    auto* branch = local.path_reader.PhysicalBranch();
    const auto& first = global.tasks[task_index];
    const auto& file = global.file_plans[first.file_plan_idx];
    local.prefetch_group_end = local.task_group_end;
    const auto* entries = branch ? branch->GetBasketEntry() : nullptr;
    const auto* sizes = branch ? branch->GetBasketBytes() : nullptr;
    if (!entries || !sizes)
    {
        queue.StartEntries(0, 0, std::vector<RootPrefetchBasket>{});
        return;
    }
    const auto max_baskets = static_cast<uint64_t>(std::max(0, branch->GetMaxBaskets()));
    const auto branch_end = static_cast<uint64_t>(std::max<Long64_t>(0, branch->GetEntries()));
    std::unordered_map<uint32_t, RootPrefetchBasket> unique;
    uint64_t previous = 0;
    uint64_t begin = file.total_entries;
    uint64_t end = 0;
    for (idx_t index = task_index; index < local.prefetch_group_end; ++index)
    {
        const auto& task = global.tasks[index];
        if (task.file_plan_idx != first.file_plan_idx)
        {
            throw InternalException("ROOT prefetch file group contains a different file");
        }
        const auto wanted = ClipTaskEntries(global, task);
        if (wanted.begin >= wanted.end)
        {
            continue;
        }
        if (wanted.begin < previous)
        {
            // The queue advances in entry order; retain demand reads for nonmonotone layouts.
            queue.StartEntries(0, 0, std::vector<RootPrefetchBasket>{});
            return;
        }
        previous = wanted.end;
        begin = std::min(begin, wanted.begin);
        end = std::max(end, wanted.end);
        const uint64_t basket_end = static_cast<uint64_t>(task.basket_id) + task.basket_count;
        if (basket_end > max_baskets)
        {
            throw IOException("Indexed ROOT basket number exceeds physical branch metadata");
        }
        for (uint64_t basket = task.basket_id; basket < basket_end; ++basket)
        {
            const auto pos = branch->GetBasketSeek(static_cast<Int_t>(basket));
            const auto len = sizes[basket];
            if (pos <= 0 || len <= 0)
            {
                continue;
            }
            const auto offset = static_cast<uint64_t>(pos);
            if (offset < task.physical_offset || offset - task.physical_offset > task.compressed_size ||
                static_cast<uint64_t>(len) > task.compressed_size - (offset - task.physical_offset))
            {
                throw IOException("Indexed ROOT basket position differs from the physical access plan");
            }
            if (entries[basket] < 0)
            {
                continue;
            }
            const auto physical_begin = static_cast<uint64_t>(entries[basket]);
            const auto physical_end = basket + 1 < max_baskets && entries[basket + 1] > entries[basket]
                                          ? static_cast<uint64_t>(entries[basket + 1]) : branch_end;
            const auto limit = std::min(wanted.end, physical_end);
            const auto selected = NextSelectedEntry(
                global.local_entry_range.entries ? &*global.local_entry_range.entries : nullptr,
                global.event_intervals ? &*global.event_intervals : nullptr,
                std::max(wanted.begin, physical_begin), limit, file.event_base);
            if (selected >= limit)
            {
                continue;
            }
            const auto id = static_cast<uint32_t>(basket);
            auto inserted = unique.emplace(id, RootPrefetchBasket{branch, id, selected, physical_end});
            if (!inserted.second)
            {
                inserted.first->second.entry_begin = std::min(selected, inserted.first->second.entry_begin);
            }
        }
    }
    std::vector<RootPrefetchBasket> baskets;
    baskets.reserve(unique.size());
    for (const auto& item : unique)
    {
        baskets.push_back(item.second);
    }
    queue.StartEntries(begin, end, std::move(baskets));
    SyncPrefetchCounters(local, global);
}

} // namespace

bool ClaimTask(const DatasetBindData& bind, DatasetGlobalState& global,
                                    DatasetLocalState& local)
{
    DatasetTimingScope timing(global.reader_task_timing, global.reader_timing_enabled);
    while (true)
    {
        idx_t task_index = 0;
        const auto* groups = global.task_groups.empty() ? nullptr : &global.task_groups[0];
        if (!ClaimRootFileTask(groups, global.task_groups.size(), global.next_group, local.next_task_in_group,
                               local.task_group_end, task_index, local.file_cache_bytes))
        {
            return false;
        }
        local.current_task = global.tasks[task_index];
        const auto& file_plan = global.file_plans[local.current_task.file_plan_idx];
        const auto wanted = ClipTaskEntries(global, local.current_task);
        const auto count = local.current_task.entry_end - local.current_task.entry_begin;
        global.skipped_entries.fetch_add(count - (wanted.end - wanted.begin), std::memory_order_relaxed);
        if (wanted.begin >= wanted.end)
        {
            global.completed_tasks.fetch_add(1, std::memory_order_acq_rel);
            continue;
        }
        local.current_task.entry_begin = wanted.begin;
        local.current_task.entry_end = wanted.end;
        const bool new_file_context = !local.file || local.open_uri != file_plan.root_uri ||
                                      local.open_schema != file_plan.schema_id;
        OpenTaskFile(bind, global, local, local.current_task);
        if (local.planned_prefetch_queue && local.planned_prefetch_queue->Enabled() &&
            (new_file_context || task_index >= local.prefetch_group_end))
        {
            StartDatasetPrefetch(local, global, task_index);
        }
        local.current_entry = local.current_task.entry_begin;
        local.typed_values.clear();
        local.flat_indices.clear();
        local.value_offset = 0;
        local.has_task = true;
        return true;
    }
}

bool LoadNextEntry(ClientContext& context, const DatasetBindData& bind, DatasetLocalState& local,
                                        DatasetGlobalState& global)
{
    DatasetTimingScope timing(global.reader_decode_timing, global.reader_timing_enabled);
    const auto debug_event = RootDiagnosticEventFk();
    auto debug_entry = [&](const char* stage, uint64_t entry)
    {
        const auto& file_plan = global.file_plans[local.current_task.file_plan_idx];
        if (debug_event && *debug_event >= file_plan.event_base &&
            *debug_event - file_plan.event_base == entry)
        {
            std::fprintf(stderr, "[ROOT4DUCKDB][JOIN_DEBUG] tid=%llu path=%s stage=%s event_fk=%llu entry=%llu "
                         "file_id=%s\n",
                         static_cast<unsigned long long>(RootDiagnosticTid()), bind.logical_path.c_str(), stage,
                         static_cast<unsigned long long>(*debug_event), static_cast<unsigned long long>(entry),
                         file_plan.file_id.c_str());
        }
    };
    // Cursor pages are bounded independently of the number of values in an entry.
    auto consume_page = [&]() -> bool
    {
        local.typed_values.clear();
        local.flat_indices.clear();
        const auto source =
            local.path_reader.ReadNumericPage(STANDARD_VECTOR_SIZE, local.typed_values, local.flat_indices);
        if (source == RootNumericPageSource::NONE)
        {
            local.path_reader.EndNumericPage();
            return false;
        }
        const auto decoded = local.typed_values.size();
        if (source == RootNumericPageSource::SERIALIZED)
        {
            ++local.pending_serialized_page_calls;
            local.pending_serialized_values += decoded;
        }
        local.pending_decoded_values += decoded;
        local.value_offset = 0;
        return decoded != 0;
    };
    PrepareStructuralSelection(context, bind, global, local);
    if (local.path_reader.HasNumericPage() && consume_page())
    {
        return true;
    }
    while (local.current_entry < local.current_task.entry_end)
    {
        const auto& file_plan = global.file_plans[local.current_task.file_plan_idx];
        const auto next = NextSelectedEntry(
            global.local_entry_range.entries ? &*global.local_entry_range.entries : nullptr,
            global.event_intervals ? &*global.event_intervals : nullptr,
            local.current_entry, local.current_task.entry_end, file_plan.event_base);
        if (next > local.current_entry)
        {
            global.skipped_entries.fetch_add(next - local.current_entry, std::memory_order_relaxed);
            local.current_entry = next;
        }
        if (next >= local.current_task.entry_end)
        {
            break;
        }
        const auto entry = local.current_entry++;
        ++local.progress_pending_entries;
        if (local.progress_pending_entries >= DATASET_PROGRESS_BATCH_ENTRIES)
        {
            FlushReadCounters(local, global);
        }
        if (entry > std::numeric_limits<uint64_t>::max() - file_plan.event_base)
        {
            throw IOException("Indexed ROOT event_fk exceeds UINT64 range");
        }
        debug_entry("entry_seen", entry);
        if (!PassesDatasetEntryFilters(context, local, bind, global, entry))
        {
            debug_entry("entry_filter_rejected", entry);
            continue;
        }
        if (local.planned_prefetch_queue && local.planned_prefetch_queue->AdvanceEntry(entry))
        {
            SyncPrefetchCounters(local, global);
        }
        RootEntryReader object_entry(local.object_reader);
        object_entry.Begin(entry);
        if (!PassesPathPredicates(bind, local, object_entry, entry))
        {
            local.pending_get_entry_calls += object_entry.LoadCount();
            debug_entry("path_filter_rejected", entry);
            continue;
        }
        local.pending_get_entry_calls += object_entry.LoadCount();
        const auto prior_loads = object_entry.LoadCount();
        if (global.graph_coordinates && local.path_reader.SerializedActive())
        {
            const auto* coordinates = global.graph_coordinates->Find(file_plan.file_id, entry,
                                                                      file_plan.event_base + entry);
            if (!coordinates)
            {
                continue;
            }
            local.entry_selection = local.entry_selection.Intersect(*coordinates);
            local.entry_selection_active = !local.entry_selection.IsAll();
        }
        if (local.entry_selection.Empty()) continue;
        const SelectionSpanSet* selection = local.entry_selection_active ? &local.entry_selection : nullptr;
        if (local.path_reader.SerializedActive() && global.structural_selection_active &&
            !local.structural_selection.IsAll())
        {
            if (local.entry_selection.IsAll())
            {
                selection = &local.structural_selection;
            }
            else
            {
                local.entry_selection = local.entry_selection.Intersect(local.structural_selection);
                if (local.entry_selection.Empty()) continue;
                local.entry_selection_active = !local.entry_selection.IsAll();
                selection = local.entry_selection_active ? &local.entry_selection : nullptr;
            }
        }
        if (selection && selection->Empty()) continue;
        const auto started = local.path_reader.BeginNumericEntry(
            entry, &object_entry, 0, local.typed_values, local.flat_indices, {true, selection});
        local.pending_get_entry_calls += object_entry.LoadCount() - prior_loads;
        if (started.fallback_activated)
        {
            global.fallback_files.fetch_add(1);
        }
        if (started.attempt_decoded)
        {
            ++local.pending_serialized_entry_calls;
            local.pending_serialized_values += local.typed_values.size();
        }
        if (started.route == RootNumericEntryRoute::NONE)
        {
            debug_entry("no_numeric_values", entry);
            continue;
        }
        debug_entry("entry_started", entry);
        local.value_event_fk = file_plan.event_base + entry;
        local.value_entry_id = entry;
        local.value_source_id = file_plan.file_id;
        local.value_offset = 0;
        if (started.route == RootNumericEntryRoute::SERIALIZED_VALUES)
        {
            const idx_t decoded_count = local.typed_values.size();
            local.pending_decoded_values += decoded_count;
            if (decoded_count != 0)
            {
                return true;
            }
            continue;
        }
        if (started.route == RootNumericEntryRoute::SERIALIZED_PAGE)
        {
            ++local.pending_serialized_entry_calls;
        }
        if (consume_page())
        {
            return true;
        }
    }
    return false;
}

} // namespace dataset_execution

} // namespace duckdb::rootlake
