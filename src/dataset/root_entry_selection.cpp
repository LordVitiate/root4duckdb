#include "root4duckdb/dataset/root_entry_selection.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_catalog.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_predicates.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "duckdb/main/connection.hpp"

#include <algorithm>
#include <limits>


namespace duckdb::rootlake
{

static std::unordered_map<std::string, std::vector<EntryInterval>>
LoadPredicateIntervals(ClientContext& context, const DatasetBindData& bind, const PathPredicateBinding& predicate,
                       const std::unordered_map<std::string, std::vector<EntryInterval>>* candidates,
                       uint64_t& basket_counter, uint64_t& bloom_bytes)
{
    const auto files_relation = CatalogIndexRelationSQL(bind.sources, "files",
                                                        predicate.schemas, predicate.source_snapshot_id);
    const auto baskets_relation = CatalogIndexRelationSQL(bind.sources, "baskets",
                                                          predicate.schemas, predicate.source_snapshot_id);
    std::string snapshot_clause;
    if (!predicate.source_snapshot_id.empty())
    {
        snapshot_clause = " AND f.snapshot_id=" + SqlLiteral(predicate.source_snapshot_id) +
                          " AND b.snapshot_id=" + SqlLiteral(predicate.source_snapshot_id);
    }
    std::string candidate_clause;
    if (candidates)
    {
        // One conservative envelope per source; exact disjoint intervals are checked below.
        // Do not expand millions of selected entries into SQL literals.
        std::string sources;
        for (const auto& entry : *candidates)
        {
            if (entry.second.empty())
            {
                continue;
            }
            if (!sources.empty())
            {
                sources += ',';
            }
            sources += "(" + SqlLiteral(entry.first) + "," + std::to_string(entry.second.front().begin) +
                       "::UBIGINT," + std::to_string(entry.second.back().end) + "::UBIGINT)";
        }
        if (sources.empty())
        {
            return {};
        }
        candidate_clause = " AND EXISTS (SELECT 1 FROM (VALUES " + sources +
                           ") AS selected(file_id,entry_begin,entry_end) WHERE selected.file_id=f.file_id"
                           " AND b.entry_begin<selected.entry_end AND b.entry_end>selected.entry_begin)";
    }
    const bool needs_bloom = !bind.entry_selection_active && UsesDoubleBackedValueMetadata(predicate.value_type) &&
                             (predicate.op == PathPredicateOp::EQ || predicate.op == PathPredicateOp::IN);
    const auto sql = "SELECT f.file_id, b.entry_begin, b.entry_end, b.min_value, b.max_value, b.nan_count, "
                     "b.pos_inf_count, b.neg_inf_count, " +
                     std::string(needs_bloom ? "b.bloom_filter" : "NULL::BLOB") + " FROM " + baskets_relation +
                     " b JOIN " + files_relation +
                     " f ON f.file_id=b.file_id AND f.column_id=b.column_id WHERE b.column_id IN " +
                     IdListSQL(predicate.schemas, true) + " AND f.schema_id IN " + IdListSQL(predicate.schemas, false) +
                     snapshot_clause + candidate_clause;
    Connection connection(*context.db);
    auto result = connection.Submit(sql);
    if (result->HasError())
    {
        throw IOException("plan predicate ROOT basket scan: " + result->GetError());
    }
    QueryResultStream<> stream(std::move(result));
    std::unordered_map<std::string, std::vector<EntryInterval>> intervals;
    while (auto chunk = stream.Fetch())
    {
        for (idx_t row = 0; row < chunk->size(); ++row)
        {
            ++basket_counter;
            const auto source_id = chunk->GetValue(0, row).ToString();
            const auto begin = chunk->GetValue(1, row).GetValue<uint64_t>();
            const auto end = chunk->GetValue(2, row).GetValue<uint64_t>();
            if (candidates)
            {
                const auto selected = candidates->find(source_id);
                if (selected == candidates->end())
                {
                    continue;
                }
                const auto& ranges = selected->second;
                const auto range = FirstOverlappingInterval(ranges, begin);
                if (range == ranges.end() || range->begin >= end)
                {
                    continue;
                }
            }
            if (!chunk->GetValue(8, row).IsNull())
            {
                bloom_bytes += StringValue::Get(chunk->GetValue(8, row)).size();
            }
            if (!PredicateMetadataMayMatch(predicate, chunk->GetValue(3, row), chunk->GetValue(4, row),
                                           chunk->GetValue(5, row).GetValue<uint64_t>(),
                                           chunk->GetValue(6, row).GetValue<uint64_t>(),
                                           chunk->GetValue(7, row).GetValue<uint64_t>(), chunk->GetValue(8, row)))
            {
                continue;
            }
            intervals[source_id].push_back({begin, end});
        }
    }
    if (stream.HasError())
    {
        throw IOException("plan predicate ROOT basket scan: " + stream.GetError());
    }
    for (auto& entry : intervals)
    {
        NormalizeIntervals(entry.second);
    }
    return intervals;
}

void BuildPredicateIntersection(ClientContext& context, const DatasetBindData& bind, DatasetGlobalState& global)
{
    if (bind.entry_selection_active)
    {
        global.candidate_intervals = bind.entry_selection;
    }
    if (bind.path_predicates.empty())
    {
        return;
    }
    bool first = !bind.entry_selection_active;
    for (const auto& predicate : bind.path_predicates)
    {
        if (!first && global.candidate_intervals.empty())
        {
            break;
        }
        auto intervals = LoadPredicateIntervals(context, bind, predicate, first ? nullptr : &global.candidate_intervals,
                                                global.predicate_index_baskets, global.bloom_metadata_bytes);
        if (first)
        {
            global.candidate_intervals = std::move(intervals);
            first = false;
            continue;
        }
        std::unordered_map<std::string, std::vector<EntryInterval>> intersection;
        for (const auto& entry : global.candidate_intervals)
        {
            auto other = intervals.find(entry.first);
            if (other == intervals.end())
            {
                continue;
            }
            auto common = IntersectIntervals(entry.second, other->second);
            if (!common.empty())
            {
                intersection.try_emplace(entry.first, std::move(common));
            }
        }
        global.candidate_intervals.swap(intersection);
        ++global.predicate_intersections;
        if (global.candidate_intervals.empty())
        {
            break;
        }
    }
    for (const auto& entry : global.candidate_intervals)
    {
        global.predicate_candidate_intervals += entry.second.size();
    }
}

} // namespace duckdb::rootlake
