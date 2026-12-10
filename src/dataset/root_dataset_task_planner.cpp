#include "root4duckdb/dataset/root_file_task_scheduler.hpp"
#include "root4duckdb/dataset/root_dataset_task_planner.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_catalog.hpp"
#include "root4duckdb/dataset/root_dataset_filters.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_predicates.hpp"
#include "root4duckdb/dataset/root_entry_selection.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "duckdb/planner/filter/expression_filter.hpp"
#include "duckdb/main/connection.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <memory>
#include <limits>
#include <vector>
#include <system_error>
#include <utility>
#include <sys/stat.h>

namespace duckdb::rootlake
{

/// Measures catalog and basket planning without affecting the plan.
class DatasetPlanningTimer
{
  public:
    explicit DatasetPlanningTimer(uint64_t& elapsed_us_p);
    ~DatasetPlanningTimer();

  private:
    uint64_t& elapsed_us;
    std::chrono::steady_clock::time_point started;
};

DatasetPlanningTimer::DatasetPlanningTimer(uint64_t& elapsed_us_p)
    : elapsed_us(elapsed_us_p), started(std::chrono::steady_clock::now())
{
}

DatasetPlanningTimer::~DatasetPlanningTimer()
{
    elapsed_us = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
}


static void ValidateDisjointEntries(const DatasetGlobalState& global)
{
    std::vector<std::pair<uint64_t, uint64_t>> ranges;
    ranges.reserve(global.tasks.size());
    for (const auto& task : global.tasks)
    {
        const auto& file = global.file_plans[task.file_plan_idx];
        if (task.entry_begin >= task.entry_end || task.entry_end > file.total_entries ||
            task.entry_end > std::numeric_limits<uint64_t>::max() - file.event_base)
        {
            throw IOException("Invalid indexed ROOT entry interval for structural aggregation");
        }
        ranges.emplace_back(file.event_base + task.entry_begin, file.event_base + task.entry_end);
    }
    std::sort(ranges.begin(), ranges.end());
    for (size_t i = 1; i < ranges.size(); ++i)
    {
        if (ranges[i].first < ranges[i - 1].second)
        {
            throw IOException("Overlapping indexed ROOT entry intervals for structural aggregation");
        }
    }
}

void DatasetTaskPlanner::Plan(ClientContext& context, const DatasetBindData& bind, DatasetGlobalState& global,
                              optional_ptr<TableFilterSet> filters) const
{
    const DatasetPlanningTimer planning_timer(global.planning_time_us);
    ValidateFreshIndex(context, bind);

    const auto debug_event = RootDiagnosticEventFk();
    auto debug_plan = [&](const char* stage)
    {
        if (!debug_event)
        {
            return;
        }
        uint64_t matching = 0;
        for (const auto& task : global.tasks)
        {
            const auto& file = global.file_plans[task.file_plan_idx];
            if (*debug_event < file.event_base)
            {
                continue;
            }
            const auto entry = *debug_event - file.event_base;
            if (entry < task.entry_begin || entry >= task.entry_end)
            {
                continue;
            }
            if (matching < 3)
            {
                std::fprintf(stderr, "[ROOT4DUCKDB][JOIN_DEBUG] tid=%llu path=%s stage=task event_fk=%llu file_id=%s "
                             "basket=%u event_base=%llu entries=[%llu,%llu)\n",
                             static_cast<unsigned long long>(RootDiagnosticTid()), bind.logical_path.c_str(),
                             static_cast<unsigned long long>(*debug_event), file.file_id.c_str(), task.basket_id,
                             static_cast<unsigned long long>(file.event_base),
                             static_cast<unsigned long long>(task.entry_begin),
                             static_cast<unsigned long long>(task.entry_end));
            }
            ++matching;
        }
        std::fprintf(stderr, "[ROOT4DUCKDB][JOIN_DEBUG] tid=%llu path=%s stage=%s event_fk=%llu filters=%u "
                     "range_enabled=%u range=[%llu,%llu] tasks=%zu target_tasks=%llu "
                     "planned_files=%llu planned_baskets=%llu\n",
                     static_cast<unsigned long long>(RootDiagnosticTid()), bind.logical_path.c_str(), stage,
                     static_cast<unsigned long long>(*debug_event),
                     global.filters && global.filters->HasFilters() ? 1U : 0U,
                     global.has_event_range ? 1U : 0U, static_cast<unsigned long long>(global.event_lower),
                     static_cast<unsigned long long>(global.event_upper), global.tasks.size(),
                     static_cast<unsigned long long>(matching), static_cast<unsigned long long>(global.planned_files),
                     static_cast<unsigned long long>(global.planned_baskets));
    };
    if (filters)
    {
        global.filters = filters->Copy();
        PartitionRootRowFilters(
            *global.filters, global.scan_column_ids,
            [&](idx_t column)
            {
                return column == 0 || column == bind.source_id_column || column == bind.entry_id_column;
            },
            global.entry_filters, global.element_filters);
        for (const auto& filter : global.filters->GetMultiColumnFilters())
        {
            const auto& expression = filter->Cast<ExpressionFilter>();
            RootMultiColumnFilterBinding binding{expression.expr.get(), {}};
            for (const auto& index : expression.column_indexes)
            {
                const auto position = index.GetIndex();
                if (position >= global.scan_column_ids.size())
                {
                    throw InternalException("ROOT multi-column filter references an invalid scan column");
                }
                binding.columns.push_back(global.scan_column_ids[position]);
            }
            global.multi_column_filters.push_back(std::move(binding));
        }
    }
    global.structural_selection_active = bind.root_access.reader_mode != RootReaderMode::OBJECT &&
        std::any_of(global.element_filters.begin(), global.element_filters.end(), [&](const RootFilterBinding& binding)
                    { return binding.column_id > 0 && binding.column_id <= bind.index_names.size(); });
    global.structural_selection_active = global.structural_selection_active ||
        (bind.root_access.reader_mode != RootReaderMode::OBJECT && !bind.structural_filters.empty());
    if (bind.root_access.reader_mode != RootReaderMode::OBJECT)
    {
        for (const auto& filter : global.multi_column_filters)
        {
            if (!filter.columns.empty() && std::all_of(filter.columns.begin(), filter.columns.end(),
                [&](idx_t col) { return col > 0 && col <= bind.index_names.size(); }))
            {
                global.structural_selection_active = true;
            }
        }
    }
    // entry_id is file-local; event_fk includes event_base and is dataset-global.
    constexpr column_t kEventFkOutputColumn = 0;
    global.local_entry_range = bind.entry_pruning;
    if (auto entry_filter = FilterForFullColumn(global, static_cast<column_t>(bind.entry_id_column)))
    {
        global.local_entry_range = IntersectRootUnsignedRanges(
            global.local_entry_range, ExtractRootUnsignedRange(*entry_filter));
    }
    if (global.local_entry_range.impossible)
    {
        debug_plan("entry_range_impossible");
        return;
    }
    MergeEventRangeIntoGlobal(global, bind.event_pruning);
    if (auto event_fk_filter = FilterForFullColumn(global, kEventFkOutputColumn))
    {
        MergeEventRangeIntoGlobal(global, ExtractRootUnsignedRange(*event_fk_filter));
    }
    if (global.event_range_impossible)
    {
        debug_plan("event_range_impossible");
        return;
    }
    if (global.filters)
    {
        for (const auto& entry : *global.filters)
        {
            if (RejectsAllMaterializedRows(entry.Filter()))
            {
                debug_plan("materialized_filter_impossible");
                return;
            }
        }
    }
    BuildPredicateIntersection(context, bind, global);
    const bool interval_filter_active = bind.entry_selection_active || !bind.path_predicates.empty();
    if (interval_filter_active && global.candidate_intervals.empty())
    {
        debug_plan("predicate_intersection_empty");
        return;
    }
    const auto files_relation = CatalogIndexRelationSQL(bind.sources, "files", bind.schemas, bind.sources.snapshot_id);
    const auto baskets_relation = CatalogIndexRelationSQL(bind.sources, "baskets",
                                                          bind.schemas, bind.sources.snapshot_id);
    {
        Connection metrics(*context.db);
        std::string totals_filter = " WHERE f.column_id IN " + IdListSQL(bind.schemas, true) + " AND f.schema_id IN " +
                                    IdListSQL(bind.schemas, false);
        if (!bind.sources.snapshot_id.empty())
        {
            totals_filter += " AND f.snapshot_id=" + SqlLiteral(bind.sources.snapshot_id);
        }
        auto totals =
            metrics.Query("SELECT count(DISTINCT f.file_id)::UBIGINT, COALESCE(sum(f.basket_count),0)::UBIGINT, "
                          "COALESCE(sum(f.value_count),0)::UBIGINT FROM " +
                          files_relation + " f" + totals_filter);
        EnsureQueryOK(*totals, "read ROOT catalog totals");
        auto chunk = totals->Fetch();
        if (!chunk || chunk->size() != 1)
        {
            throw IOException("ROOT catalog totals query returned no row");
        }
        global.catalog_files = chunk->GetValue(0, 0).GetValue<uint64_t>();
        global.catalog_baskets = chunk->GetValue(1, 0).GetValue<uint64_t>();
    }
    std::string predicate;
    if (!bind.sources.snapshot_id.empty())
    {
        predicate += " AND f.snapshot_id = " + SqlLiteral(bind.sources.snapshot_id);
        predicate += " AND b.snapshot_id = " + SqlLiteral(bind.sources.snapshot_id);
    }
    if (UsesDoubleBackedValueMetadata(bind.value_type))
    {
        if (auto value_filter = FilterForFullColumn(global, static_cast<column_t>(bind.value_column)))
        {
            const auto file_clause = ZonemapClause(*value_filter, "f.min_value", "f.max_value", bind.value_type);
            const auto basket_clause = ZonemapClause(*value_filter, "b.min_value", "b.max_value", bind.value_type);
            if (!file_clause.empty())
            {
                predicate += " AND ((" + file_clause + ") OR f.nan_count > 0)";
            }
            if (!basket_clause.empty())
            {
                predicate += " AND ((" + basket_clause + ") OR b.nan_count > 0)";
            }
        }
    }
    if (global.local_entry_range.known)
    {
        predicate += " AND b.entry_begin <= " + std::to_string(global.local_entry_range.upper);
        predicate += " AND b.entry_end > " + std::to_string(global.local_entry_range.lower);
    }
    if (auto event_fk_filter = FilterForFullColumn(global, kEventFkOutputColumn))
    {
        const auto file_clause =
            ZonemapClause(*event_fk_filter, "f.event_base", "f.event_base + f.total_entries - 1", LogicalType::UBIGINT);
        const auto basket_clause = ZonemapClause(*event_fk_filter, "f.event_base + b.entry_begin",
                                                 "f.event_base + b.entry_end - 1", LogicalType::UBIGINT);
        if (!file_clause.empty())
        {
            predicate += " AND (" + file_clause + ")";
        }
        if (!basket_clause.empty())
        {
            predicate += " AND (" + basket_clause + ")";
        }
    }
    if (auto source_filter = FilterForFullColumn(global, static_cast<column_t>(bind.source_id_column)))
    {
        const auto source_clause = ExactStringFilterClause(*source_filter, "f.file_id");
        if (!source_clause.empty())
        {
            predicate += " AND (" + source_clause + ")";
        }
    }
    auto value_filter = FilterForFullColumn(global, static_cast<column_t>(bind.value_column));
    const bool needs_bloom = UsesDoubleBackedValueMetadata(bind.value_type) && value_filter &&
                             FilterNeedsBloom(*value_filter) && !bind.entry_selection_active;
    const auto sql = "SELECT f.file_id, f.root_uri, f.tree_name, f.schema_id, f.event_base, f.file_size, f.mtime_ns, "
                     "b.basket_id, b.entry_begin, b.entry_end, b.flat_value_begin, b.value_count, b.physical_offset, "
                     "b.compressed_size, " +
                     std::string(needs_bloom ? "b.bloom_filter" : "NULL::BLOB") + ", " +
                     "NULL::BLOB, f.total_entries, f.basket_count FROM " + baskets_relation +
                     " b JOIN " + files_relation +
                     " f ON f.file_id=b.file_id AND f.column_id=b.column_id WHERE b.column_id IN " +
                     IdListSQL(bind.schemas, true) + " AND f.schema_id IN " + IdListSQL(bind.schemas, false) +
                     predicate + " ORDER BY f.root_uri, b.physical_offset";
    if (debug_event)
    {
        std::fprintf(stderr, "[ROOT4DUCKDB][JOIN_DEBUG] tid=%llu path=%s stage=metadata_sql sql=%s\n",
                     static_cast<unsigned long long>(RootDiagnosticTid()), bind.logical_path.c_str(), sql.c_str());
    }
    Connection connection(*context.db);
    auto result = connection.Submit(sql);
    if (result->HasError())
    {
        throw IOException("plan ROOT basket scan: " + result->GetError());
    }
    QueryResultStream<> stream(std::move(result));
    const bool can_stop_after_row_limit = bind.row_limit != std::numeric_limits<uint64_t>::max() &&
                                          (!global.filters || !global.filters->HasFilters()) && !interval_filter_active;
    bool row_limit_planned = false;
    while (auto chunk = stream.Fetch())
    {
        for (idx_t row = 0; row < chunk->size(); ++row)
        {
            auto file_id = chunk->GetValue(0, row).GetValue<std::string>();
            if (global.file_plans.empty() || global.file_plans.back().file_id != file_id)
            {
                global.file_plans.push_back(
                    {std::move(file_id), chunk->GetValue(1, row).GetValue<std::string>(),
                     chunk->GetValue(2, row).GetValue<std::string>(), chunk->GetValue(3, row).GetValue<std::string>(),
                     chunk->GetValue(4, row).GetValue<uint64_t>(), chunk->GetValue(16, row).GetValue<uint64_t>(),
                     chunk->GetValue(17, row).GetValue<uint64_t>()});
            }
            RootBasketTask task;
            task.file_plan_idx = global.file_plans.size() - 1;
            const auto& file_plan = global.file_plans[task.file_plan_idx];
            task.basket_id = chunk->GetValue(7, row).GetValue<uint32_t>();
            task.entry_begin = chunk->GetValue(8, row).GetValue<uint64_t>();
            task.entry_end = chunk->GetValue(9, row).GetValue<uint64_t>();
            task.flat_value_begin = chunk->GetValue(10, row).GetValue<uint64_t>();
            task.value_count = chunk->GetValue(11, row).GetValue<uint64_t>();
            task.physical_offset = chunk->GetValue(12, row).GetValue<uint64_t>();
            task.compressed_size = chunk->GetValue(13, row).GetValue<uint32_t>();
            if (task.compressed_size > std::numeric_limits<uint64_t>::max() - task.physical_offset)
            {
                throw IOException("Indexed ROOT basket extends beyond the addressable file range: " +
                                  file_plan.root_uri);
            }
            const auto bloom_value = chunk->GetValue(14, row);
            if (value_filter && !bloom_value.IsNull())
            {
                const auto& bloom = StringValue::Get(bloom_value);
                global.bloom_metadata_bytes += bloom.size();
                if (!BloomMayContainFilter(*value_filter, bloom, bind.value_type))
                {
                    continue;
                }
            }
            bool counted_basket = false;
            const auto append_candidate = [&](RootBasketTask candidate)
            {
                const auto next = NextSelectedEntry(
                    global.local_entry_range.entries ? &*global.local_entry_range.entries : nullptr,
                    global.event_intervals ? &*global.event_intervals : nullptr,
                    candidate.entry_begin, candidate.entry_end, file_plan.event_base);
                if (next >= candidate.entry_end)
                {
                    return;
                }
                if (!counted_basket)
                {
                    if (candidate.compressed_size >
                            std::numeric_limits<uint64_t>::max() - global.planned_compressed_bytes ||
                        candidate.value_count > std::numeric_limits<uint64_t>::max() - global.planned_values ||
                        global.planned_baskets == std::numeric_limits<uint64_t>::max())
                    {
                        throw IOException("Indexed ROOT basket counters exceed their supported range");
                    }
                    global.planned_compressed_bytes += candidate.compressed_size;
                    global.planned_values += candidate.value_count;
                    ++global.planned_baskets;
                    counted_basket = true;
                }
                auto& selected_file = global.file_plans[candidate.file_plan_idx];
                if (!selected_file.selected)
                {
                    selected_file.selected = true;
                    ++global.planned_files;
                }
                if (!global.tasks.empty())
                {
                    auto& previous = global.tasks.back();
                    const uint64_t previous_end = previous.physical_offset + previous.compressed_size;
                    const bool ordered = candidate.physical_offset >= previous_end;
                    const uint64_t gap =
                        ordered ? candidate.physical_offset - previous_end : std::numeric_limits<uint64_t>::max();
                    if (previous.file_plan_idx == candidate.file_plan_idx &&
                        previous.entry_end == candidate.entry_begin && !previous.section_map &&
                        !candidate.section_map && ordered && gap <= bind.coalesce_gap_bytes)
                    {
                        if (candidate.value_count > std::numeric_limits<uint64_t>::max() - previous.value_count ||
                            previous.basket_count == std::numeric_limits<uint32_t>::max())
                        {
                            throw IOException("Coalesced ROOT basket task exceeds its supported range");
                        }
                        previous.entry_end = candidate.entry_end;
                        previous.value_count += candidate.value_count;
                        previous.compressed_size =
                            candidate.physical_offset + candidate.compressed_size - previous.physical_offset;
                        previous.basket_count += 1;
                        return;
                    }
                }
                global.tasks.push_back(std::move(candidate));
            };
            if (!interval_filter_active)
            {
                append_candidate(std::move(task));
            }
            else
            {
                auto candidates = global.candidate_intervals.find(file_plan.file_id);
                if (candidates == global.candidate_intervals.end())
                {
                    continue;
                }
                const auto& intervals = candidates->second;
                auto interval = FirstOverlappingInterval(intervals, task.entry_begin);
                for (; interval != intervals.end() && interval->begin < task.entry_end; ++interval)
                {
                    const uint64_t begin = std::max(task.entry_begin, interval->begin);
                    const uint64_t end = std::min(task.entry_end, interval->end);
                    if (begin >= end)
                    {
                        continue;
                    }
                    auto clipped = task;
                    clipped.entry_begin = begin;
                    clipped.entry_end = end;
                    append_candidate(std::move(clipped));
                }
            }
            if (can_stop_after_row_limit && global.planned_values >= bind.row_limit)
            {
                row_limit_planned = true;
                break;
            }
        }
        if (row_limit_planned)
        {
            break;
        }
    }
    if (stream.HasError())
    {
        throw IOException("plan ROOT basket scan: " + stream.GetError());
    }
    global.skipped_files =
        global.catalog_files >= global.planned_files ? global.catalog_files - global.planned_files : 0;
    global.skipped_baskets =
        global.catalog_baskets >= global.planned_baskets ? global.catalog_baskets - global.planned_baskets : 0;
    for (const auto& task : global.tasks)
    {
        if (task.compressed_size > std::numeric_limits<uint64_t>::max() - global.scheduled_read_bytes ||
            task.entry_end - task.entry_begin > std::numeric_limits<uint64_t>::max() - global.planned_entries)
        {
            throw IOException("Planned ROOT dataset counters exceed UINT64 range");
        }
        global.scheduled_read_bytes += task.compressed_size;
        global.planned_entries += task.entry_end - task.entry_begin;
    }
    if (bind.require_disjoint_entries)
    {
        ValidateDisjointEntries(global);
    }
    BuildFileTaskGroups(bind, global);
    debug_plan("planned");
}

bool DatasetTaskPlanner::SupportsMetadataCount(const DatasetBindData& bind)
{
    return bind.path_predicates.empty() && bind.structural_filters.empty() &&
           !bind.entry_selection_active && !bind.graph_coordinates &&
           !bind.entry_pruning.known && !bind.event_pruning.known;
}

void DatasetTaskPlanner::PlanMetadataCount(ClientContext& context, const DatasetBindData& bind,
                                           DatasetGlobalState& global) const
{
    const DatasetPlanningTimer planning_timer(global.planning_time_us);
    ValidateFreshIndex(context, bind);
    const auto files_relation = CatalogIndexRelationSQL(bind.sources, "files", bind.schemas, bind.sources.snapshot_id);
    std::string predicate = " WHERE f.column_id IN " + IdListSQL(bind.schemas, true) + " AND f.schema_id IN " +
                            IdListSQL(bind.schemas, false);
    if (!bind.sources.snapshot_id.empty())
    {
        predicate += " AND f.snapshot_id=" + SqlLiteral(bind.sources.snapshot_id);
    }
    Connection connection(*context.db);
    auto totals =
        connection.Query("SELECT count(DISTINCT f.file_id)::UBIGINT, COALESCE(sum(f.basket_count),0)::UBIGINT, "
                         "COALESCE(sum(f.value_count),0)::UBIGINT FROM " +
                         files_relation + " f" + predicate);
    EnsureQueryOK(*totals, "plan metadata-only ROOT count");
    auto chunk = totals->Fetch();
    if (!chunk || chunk->size() != 1)
    {
        throw IOException("ROOT metadata totals query returned no row");
    }
    global.catalog_files = chunk->GetValue(0, 0).GetValue<uint64_t>();
    global.catalog_baskets = chunk->GetValue(1, 0).GetValue<uint64_t>();
    global.metadata_total_rows = chunk->GetValue(2, 0).GetValue<uint64_t>();
    global.skipped_files = global.catalog_files;
    global.skipped_baskets = global.catalog_baskets;
}

void DatasetTaskPlanner::ValidateFreshIndex(ClientContext& context, const DatasetBindData& bind) const
{
    if (!bind.require_fresh_index)
    {
        return;
    }

    const auto files_relation = CatalogIndexRelationSQL(bind.sources, "files", bind.schemas, bind.sources.snapshot_id);
    std::string sql = "SELECT DISTINCT f.root_uri, f.file_size, f.mtime_ns FROM " + files_relation +
                      " f WHERE f.column_id IN " + IdListSQL(bind.schemas, true) + " AND f.schema_id IN " +
                      IdListSQL(bind.schemas, false);
    if (!bind.sources.snapshot_id.empty())
    {
        sql += " AND f.snapshot_id=" + SqlLiteral(bind.sources.snapshot_id);
    }

    Connection connection(*context.db);
    auto indexed_files = connection.Query(sql);
    EnsureQueryOK(*indexed_files, "validate ROOT index freshness");
    for (const auto& row : *indexed_files)
    {
        const auto root_uri = row.GetBaseValue(0).GetValue<std::string>();
        const auto indexed_size = row.GetBaseValue(1).GetValue<uint64_t>();
        const auto indexed_mtime = row.GetBaseValue(2).GetValue<int64_t>();
        if (indexed_size == 0 || indexed_mtime == 0)
        {
            throw IOException("Cannot verify ROOT index freshness: file metadata is incomplete for " + root_uri +
                              " (explicit freshness check)");
        }

        struct stat current_stat{};
        if (::stat(root_uri.c_str(), &current_stat) != 0)
        {
            const int saved_errno = errno;
            throw IOException("Cannot verify ROOT index freshness for " + root_uri + ": " +
                              std::generic_category().message(saved_errno) +
                              " (explicit freshness check)");
        }
        if (current_stat.st_size < 0 || static_cast<uint64_t>(current_stat.st_size) != indexed_size)
        {
            throw IOException("ROOT file size changed after indexing: " + root_uri);
        }
        const auto current_ns = static_cast<int64_t>(current_stat.st_mtim.tv_sec) * 1000000000LL +
                                static_cast<int64_t>(current_stat.st_mtim.tv_nsec);
        if (current_ns != indexed_mtime)
        {
            throw IOException("ROOT file mtime changed after indexing: " + root_uri + " (indexed_mtime_ns=" +
                              std::to_string(indexed_mtime) + ", current_mtime_ns=" + std::to_string(current_ns) + ")");
        }
    }
}

// A ROOT cache is useful only for a sequential, complete per-file scan.
// Sparse baskets are loaded directly by the indexed decoder without broad
// TTreeCache prefetch. Check both basket identity and entry coverage: a partial
// entry selection may retain all physical baskets while reading very few rows.
static bool ScansEntireFileSequentially(const DatasetGlobalState& global, idx_t begin, idx_t end)
{
    const auto& first = global.tasks[begin];
    const auto& file = global.file_plans[first.file_plan_idx];
    if (file.total_entries == 0 || file.total_baskets == 0)
    {
        return false;
    }
    uint64_t next_entry = 0;
    uint64_t selected_baskets = 0;
    for (idx_t i = begin; i < end; ++i)
    {
        const auto& task = global.tasks[i];
        if (task.file_plan_idx != first.file_plan_idx || task.entry_begin != next_entry ||
            task.entry_begin >= task.entry_end || task.entry_end > file.total_entries ||
            task.basket_count > file.total_baskets - selected_baskets)
        {
            return false;
        }
        selected_baskets += task.basket_count;
        next_entry = task.entry_end;
    }
    return selected_baskets == file.total_baskets && next_entry == file.total_entries;
}

void DatasetTaskPlanner::BuildFileTaskGroups(const DatasetBindData& bind, DatasetGlobalState& global) const
{
    global.task_groups.clear();
    global.tree_cache_enabled_files = 0;
    global.tree_cache_disabled_files = 0;
    idx_t begin = 0;
    while (begin < global.tasks.size())
    {
        const auto end = RootFileTaskGroupEnd(begin, global.tasks.size(), [&](idx_t index)
        {
            return global.tasks[index].file_plan_idx == global.tasks[begin].file_plan_idx;
        });
        const bool complete_scan = !global.local_entry_range.known && !global.has_event_range &&
                                   !bind.entry_selection_active && bind.path_predicates.empty() &&
                                   (!global.filters || !global.filters->HasFilters()) &&
                                   bind.row_limit == std::numeric_limits<uint64_t>::max() &&
                                   ScansEntireFileSequentially(global, begin, end);
        const auto cache_bytes = (bind.tree_cache_explicit || complete_scan) ? bind.root_access.tree_cache_bytes : 0;
        global.task_groups.push_back({begin, end, cache_bytes});
        if (cache_bytes)
        {
            ++global.tree_cache_enabled_files;
        }
        else
        {
            ++global.tree_cache_disabled_files;
        }
        begin = end;
    }
}

} // namespace duckdb::rootlake
