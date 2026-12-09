#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/direct/root_scan_selection.hpp"
#include "root4duckdb/direct/root_scan_serialized_result.hpp"
#include "root4duckdb/direct/root_scan_cached_mode.hpp"

#include <algorithm>
#include <limits>
#include <numeric>
#include <set>

namespace duckdb::rootlake::direct::execution
{
CacheResult ReadAndCacheSelectedEntry(ClientContext& context, const RootScanBindData& bind_data,
                                                        RootScanGlobalState& gstate, RootScanLocalState& lstate)
{
    const uint64_t entry = lstate.local_current_row;
    if (lstate.serialized_columns.empty())
    {
        throw IOException("selected ROOT relation has no serialized value columns");
    }
    std::set<idx_t> predicate_columns;
    for (const auto& binding : gstate.element_filters)
    {
        const auto column_id = binding.column_id;
        if (column_id < bind_data.columns.size() && !bind_data.columns[column_id].is_virtual_index &&
            !bind_data.columns[column_id].levels.empty())
        {
            predicate_columns.insert(column_id);
        }
    }
    if (predicate_columns.empty())
    {
        predicate_columns.insert(lstate.serialized_columns.front().column_id);
    }
    const auto strict_all = rootlake::SelectionSpanSet::All();
    std::set<idx_t> loaded_columns;
    const auto decode_column = [&](RootSerializedColumnState& state, const rootlake::SelectionSpanSet& selection)
    {
        const auto column_id = state.column_id;
        if (column_id >= bind_data.columns.size())
        {
            throw IOException("selected ROOT column id exceeds the bound schema");
        }
        const auto& column = bind_data.columns[column_id];
        auto& reader = lstate.path_readers[column_id];
        if (!reader.SerializedActive())
        {
            throw IOException("selected ROOT field has no serialized decoder: " + column.logical_path);
        }
        std::optional<rootlake::RootEntryReader> object_entry;
        auto object_reader = lstate.root_readers.find(column.root_class_name);
        if (object_reader != lstate.root_readers.end())
        {
            object_entry.emplace(object_reader->second);
            object_entry->Begin(entry);
        }
        const auto started = reader.BeginNumericEntry(entry, object_entry ? &*object_entry : nullptr,
                                                     static_cast<int64_t>(entry), state.values, state.indices,
                                                     {true, &selection});
        if (started.route == rootlake::RootNumericEntryRoute::SERIALIZED_PAGE)
        {
            while (reader.HasNumericPage())
            {
                const auto source = reader.ReadNumericPage(STANDARD_VECTOR_SIZE, state.page_values, state.page_indices);
                if (source == rootlake::RootNumericPageSource::NONE && !reader.HasNumericPage())
                {
                    break;
                }
                if (source != rootlake::RootNumericPageSource::SERIALIZED ||
                    state.page_values.size() > state.values.max_size() - state.values.size() ||
                    state.page_indices.size() > state.indices.max_size() - state.indices.size())
                {
                    throw IOException("selected ROOT numeric page is invalid for " + column.logical_path);
                }
                state.values.AppendBuffer(state.page_values);
                state.indices.insert(state.indices.end(), state.page_indices.begin(), state.page_indices.end());
                gstate.serialized_page_calls.fetch_add(1);
            }
            reader.EndNumericPage();
        }
        if (object_entry)
        {
            gstate.object_validation_entries.fetch_add(object_entry->LoadCount());
        }
        gstate.serialized_entries.fetch_add(1);
        gstate.serialized_values.fetch_add(state.values.size());
        RecordDirectSerializedCounters(gstate, state, reader);
        if (started.route != rootlake::RootNumericEntryRoute::SERIALIZED_PAGE &&
            started.route != rootlake::RootNumericEntryRoute::SERIALIZED_VALUES)
        {
            throw IOException("selected ROOT field did not return serialized values: " + column.logical_path);
        }
        MaterializeSerializedResult(gstate, column, entry, reader.SerializedPlan(), state.values, state.indices,
                                    lstate.cached_results[column_id]);
        loaded_columns.insert(column_id);
    };
    {
        rootlake::RootAtomicTimingScope timing(gstate.reader_predicate_timing, gstate.reader_timing_enabled);
        for (auto& state : lstate.serialized_columns)
        {
            if (predicate_columns.count(state.column_id))
            {
                decode_column(state, strict_all);
            }
        }
    }
    if (loaded_columns.size() != predicate_columns.size())
    {
        throw IOException("selected ROOT filter has no matching serialized column");
    }
    const auto& reference = lstate.cached_results[*loaded_columns.begin()];
    for (const auto column_id : loaded_columns)
    {
        const auto& result = lstate.cached_results[column_id];
        if (result.size() != reference.size() || result.flat_indices != reference.flat_indices)
        {
            throw IOException("selected ROOT predicate columns have different structural indices");
        }
    }
    BindCachedIndexSources(bind_data, gstate, lstate);
    const bool needs_sibling_selection = loaded_columns.size() < lstate.serialized_columns.size();
    std::vector<size_t> selected_positions;
    std::vector<std::vector<int32_t>> coordinates;
    selected_positions.reserve(std::min<idx_t>(reference.size(), STANDARD_VECTOR_SIZE));
    if (needs_sibling_selection)
    {
        coordinates.reserve(std::min<idx_t>(reference.size(), STANDARD_VECTOR_SIZE));
    }
    {
        rootlake::RootAtomicTimingScope timing(gstate.reader_filter_timing, gstate.reader_timing_enabled);
        std::vector<size_t> candidates;
        std::vector<size_t> survivors;
        std::vector<rootlake::RootScalarActual> actuals;
        std::vector<idx_t> passed;
        candidates.reserve(STANDARD_VECTOR_SIZE);
        survivors.reserve(STANDARD_VECTOR_SIZE);
        actuals.reserve(STANDARD_VECTOR_SIZE);
        for (size_t begin = 0; begin < reference.size(); begin += STANDARD_VECTOR_SIZE)
        {
            context.InterruptCheck();
            const auto count = std::min<size_t>(STANDARD_VECTOR_SIZE, reference.size() - begin);
            candidates.resize(count);
            std::iota(candidates.begin(), candidates.end(), begin);
            for (const auto& binding : gstate.element_filters)
            {
                actuals.clear();
                for (const auto position : candidates)
                {
                    actuals.push_back(CachedScalar(bind_data, lstate, binding.column_id, entry, position));
                }
                lstate.filter_evaluator.EvaluateBatch(context, *binding.filter, actuals, passed);
                survivors.clear();
                for (const auto index : passed)
                {
                    if (index >= candidates.size())
                    {
                        throw IOException("ROOT filter returned an invalid selection index");
                    }
                    survivors.push_back(candidates[index]);
                }
                candidates.swap(survivors);
                if (candidates.empty())
                {
                    break;
                }
            }
            for (const auto position : candidates)
            {
                selected_positions.push_back(position);
                if (needs_sibling_selection)
                {
                    const auto depth = reference.vector_names.size();
                    const auto first = reference.flat_indices.begin() + static_cast<std::ptrdiff_t>(position * depth);
                    coordinates.emplace_back(first, first + static_cast<std::ptrdiff_t>(depth));
                }
            }
        }
    }
    if (selected_positions.empty())
    {
        ++lstate.local_current_row;
        return CacheResult::CONTINUE_LOOP;
    }
    const auto selection = coordinates.empty() || coordinates.front().empty()
                               ? rootlake::SelectionSpanSet::All()
                               : rootlake::SelectionSpanSet::FromCoordinates(std::move(coordinates));
    {
        rootlake::RootAtomicTimingScope timing(gstate.reader_compact_timing, gstate.reader_timing_enabled);
        for (const auto column_id : loaded_columns)
        {
            lstate.cached_results[column_id].KeepRows(selected_positions);
        }
    }
    {
        rootlake::RootAtomicTimingScope timing(gstate.reader_selected_timing, gstate.reader_timing_enabled);
        for (auto& state : lstate.serialized_columns)
        {
            if (!loaded_columns.count(state.column_id))
            {
                const auto target_depth = static_cast<size_t>(lstate.path_readers[state.column_id].IndexDepth());
                const auto projected = selection.ProjectToDepth(target_depth);
                decode_column(state, projected);
            }
        }
    }
    const rootlake::ReadResult* sibling = nullptr;
    for (const auto column_id : lstate.projected_relation_columns)
    {
        if (!loaded_columns.count(column_id))
        {
            throw IOException("selected ROOT relation contains an unsupported projected field");
        }
        const auto& result = lstate.cached_results[column_id];
        if (sibling && (result.size() != sibling->size() || result.flat_indices != sibling->flat_indices ||
                        result.vector_names != sibling->vector_names))
        {
            throw IOException("selected ROOT sibling fields have mismatched structural coordinates");
        }
        sibling = &result;
    }
    lstate.cached_index_sources.clear();
    lstate.current_entry = entry;
    lstate.current_elem_idx = 0;
    lstate.cached_filters_applied = true;
    lstate.has_cached_entry = true;
    return CacheResult::CACHED;
}

} // namespace duckdb::rootlake::direct::execution
