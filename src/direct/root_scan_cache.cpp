#include "root4duckdb/direct/root_scan_cache.hpp"

#include "root4duckdb/direct/root_scan_cursor.hpp"
#include "root4duckdb/direct/root_scan_cached_mode.hpp"
#include "root4duckdb/direct/root_scan_entry.hpp"
#include "root4duckdb/direct/root_scan_selection.hpp"
#include "root4duckdb/direct/root_scan_serialized_result.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/reader/root_entry_reader.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace duckdb::rootlake::direct::execution
{

CacheResult ReadAndCacheEntry(ClientContext& context, const RootScanBindData& bind_data,
                              RootScanGlobalState& gstate, RootScanLocalState& lstate)
{
    lstate.cached_filters_applied = false;
    if (!lstate.cursor_entry_active)
    {
        if (!AdvanceSelectedEntry(gstate, lstate))
        {
            return CacheResult::CONTINUE_LOOP;
        }
        if (!PassesCachedFilters(context, bind_data, gstate, lstate, lstate.local_current_row, 0, true))
        {
            ++lstate.local_current_row;
            return CacheResult::CONTINUE_LOOP;
        }
    }
    const uint64_t entry = lstate.local_current_row;
    lstate.PrefetchEntry(gstate, entry, lstate.local_end_row);
    const auto entry_id = CheckedRootEntryId(entry);
    if (lstate.cursor_entry_active)
    {
        if (ReadCursorPage(bind_data, gstate, lstate))
        {
            lstate.current_elem_idx = 0;
            lstate.has_cached_entry = true;
            return CacheResult::CACHED;
        }
        EndEntryCursors(lstate);
        lstate.local_current_row++;
        return CacheResult::CONTINUE_LOOP;
    }
    lstate.cached_index_sources.clear();
    lstate.cached_results.resize(bind_data.columns.size());
    for (auto& result : lstate.cached_results)
    {
        result.Clear();
    }
    if (!gstate.element_filters.empty() && bind_data.root_access.reader_mode != rootlake::RootReaderMode::OBJECT)
    {
        const auto active = [&](idx_t column_id) { return lstate.path_readers[column_id].SerializedActive(); };
        const bool eligible = !lstate.serialized_columns.empty() &&
            std::all_of(lstate.projected_relation_columns.begin(), lstate.projected_relation_columns.end(), active) &&
            std::all_of(lstate.serialized_columns.begin(), lstate.serialized_columns.end(),
                        [&](const auto& state) { return active(state.column_id); });
        if (eligible || bind_data.root_access.reader_mode == rootlake::RootReaderMode::SERIALIZED)
        {
            return ReadAndCacheSelectedEntry(context, bind_data, gstate, lstate);
        }
    }
    rootlake::RootAtomicTimingScope full_timing(gstate.reader_full_timing, gstate.reader_timing_enabled);

    // Scalar FIXED_MEMBER siblings have a common container shape. Decode in
    // lockstep, verifying every full index tuple, never joining by page offset
    // alone. Complex or mixed-shape relations retain the original safe path.
    if (lstate.projected_relation_columns.size() > 1 &&
        lstate.serialized_columns.size() == lstate.projected_relation_columns.size())
    {
        const auto& first_state = lstate.serialized_columns.front();
        const auto& first_column = bind_data.columns[first_state.column_id];
        const auto& first_reader = lstate.path_readers[first_state.column_id];
        const auto& first_plan = first_reader.SerializedPlan();
        bool eligible = first_reader.SerializedActive() && first_reader.ValidationRemaining() == 0 &&
                        first_plan.Is(rootlake::SerializedProjectionKind::FIXED_MEMBER) &&
                        first_plan.fixed_array_length == 1 && !first_column.is_string;
        for (const auto& state : lstate.serialized_columns)
        {
            const auto& col = bind_data.columns[state.column_id];
            const auto& reader = lstate.path_readers[state.column_id];
            const auto& plan = reader.SerializedPlan();
            if (std::find(lstate.projected_relation_columns.begin(), lstate.projected_relation_columns.end(),
                          state.column_id) == lstate.projected_relation_columns.end() ||
                !reader.SerializedActive() || reader.ValidationRemaining() != 0 ||
                !plan.Is(rootlake::SerializedProjectionKind::FIXED_MEMBER) || plan.fixed_array_length != 1 ||
                col.is_string || col.index_signature != first_column.index_signature ||
                plan.root_class != first_plan.root_class || plan.container_name != first_plan.container_name ||
                plan.element_class != first_plan.element_class || plan.index_depth != first_plan.index_depth)
            {
                eligible = false;
                break;
            }
        }
        if (eligible)
        {
            auto reader_it = lstate.root_readers.find(first_column.root_class_name);
            if (reader_it == lstate.root_readers.end())
            {
                throw InternalException("synchronized direct ROOT columns have no object context");
            }
            rootlake::RootEntryReader object_entry(reader_it->second);
            object_entry.Begin(entry);
            std::vector<idx_t> started_states;
            started_states.reserve(lstate.serialized_columns.size());
            for (idx_t state_index = 0; state_index < lstate.serialized_columns.size(); ++state_index)
            {
                auto& state = lstate.serialized_columns[state_index];
                const auto started = lstate.path_readers[state.column_id].BeginNumericEntry(
                    entry, &object_entry, entry_id, state.values, state.indices);
                if (started.route != rootlake::RootNumericEntryRoute::SERIALIZED_PAGE)
                {
                    lstate.path_readers[state.column_id].EndNumericPage();
                    break;
                }
                started_states.push_back(state_index);
            }
            gstate.object_validation_entries.fetch_add(object_entry.LoadCount());
            if (started_states.size() == lstate.serialized_columns.size())
            {
                for (auto& result : lstate.cached_results)
                {
                    result.Clear();
                }
                lstate.multi_numeric_page_state_indices = std::move(started_states);
                lstate.multi_numeric_page_emitted = false;
                lstate.multi_numeric_shape_mismatch = false;
                lstate.cursor_entry_active = true;
                if (ReadCursorPage(bind_data, gstate, lstate))
                {
                    gstate.serialized_entries.fetch_add(lstate.multi_numeric_page_state_indices.size());
                    lstate.current_entry = entry;
                    lstate.current_elem_idx = 0;
                    lstate.has_cached_entry = true;
                    return CacheResult::CACHED;
                }
                const bool shape_mismatch = lstate.multi_numeric_shape_mismatch;
                EndEntryCursors(lstate);
                if (!shape_mismatch)
                {
                    lstate.local_current_row++;
                    return CacheResult::CONTINUE_LOOP;
                }
                // A mismatch on the first page has emitted nothing. The
                // established whole-entry path can still select object fallback.
            }
            else
            {
                for (const auto state_index : started_states)
                {
                    lstate.path_readers[lstate.serialized_columns[state_index].column_id].EndNumericPage();
                }
            }
        }
    }

    // One numeric relation column needs no sibling shape alignment. Let the
    // existing shared ROOT path reader produce bounded FIXED_MEMBER pages.
    if (lstate.serialized_columns.size() == 1 && lstate.projected_relation_columns.size() == 1)
    {
        auto& column_state = lstate.serialized_columns.front();
        const auto column_id = column_state.column_id;
        if (column_id == lstate.projected_relation_columns.front() && column_id < bind_data.columns.size())
        {
            auto& reader = lstate.path_readers[column_id];
            if (reader.SerializedActive() && reader.ValidationRemaining() == 0 &&
                reader.SerializedPlan().Is(rootlake::SerializedProjectionKind::FIXED_MEMBER))
            {
                const auto& column = bind_data.columns[column_id];
                auto object_reader = lstate.root_readers.find(column.root_class_name);
                if (object_reader == lstate.root_readers.end())
                {
                    throw InternalException("paged direct ROOT path has no object context");
                }
                rootlake::RootEntryReader object_entry(object_reader->second);
                object_entry.Begin(entry);
                const auto started =
                    reader.BeginNumericEntry(entry, &object_entry, entry_id, column_state.values, column_state.indices);
                gstate.object_validation_entries.fetch_add(object_entry.LoadCount());
                if (started.route == rootlake::RootNumericEntryRoute::SERIALIZED_PAGE ||
                    started.route == rootlake::RootNumericEntryRoute::OBJECT_PAGE)
                {
                    if (started.route == rootlake::RootNumericEntryRoute::SERIALIZED_PAGE)
                    {
                        gstate.serialized_entries.fetch_add(1);
                    }
                    else
                    {
                        gstate.object_fallback_entries.fetch_add(1);
                    }
                    lstate.numeric_page_column = column_id;
                    lstate.cursor_entry_active = true;
                    if (ReadCursorPage(bind_data, gstate, lstate))
                    {
                        lstate.current_entry = entry;
                        lstate.current_elem_idx = 0;
                        lstate.has_cached_entry = true;
                        return CacheResult::CACHED;
                    }
                    reader.EndNumericPage();
                    lstate.numeric_page_column = DConstants::INVALID_INDEX;
                    lstate.cursor_entry_active = false;
                    lstate.local_current_row++;
                    return CacheResult::CONTINUE_LOOP;
                }
            }
        }
    }

    std::set<idx_t> serialized_success;
    for (auto& serialized : lstate.serialized_columns)
    {
        if (serialized.column_id >= bind_data.columns.size() ||
            !lstate.path_readers[serialized.column_id].SerializedActive())
        {
            continue;
        }
        const auto& column = bind_data.columns[serialized.column_id];
        auto reader_it = lstate.root_readers.find(column.root_class_name);
        std::optional<rootlake::RootEntryReader> object_entry;
        if (reader_it != lstate.root_readers.end())
        {
            object_entry.emplace(reader_it->second);
            object_entry->Begin(entry);
        }
        const auto read = lstate.path_readers[serialized.column_id].TryReadSerialized(
            entry, object_entry ? &*object_entry : nullptr, serialized.values, serialized.indices);
        if (object_entry)
        {
            gstate.object_validation_entries.fetch_add(object_entry->LoadCount());
        }
        RecordDirectSerializedCounters(gstate, serialized, lstate.path_readers[serialized.column_id]);
        if (read.Decoded())
        {
            gstate.serialized_entries.fetch_add(1);
            gstate.serialized_values.fetch_add(serialized.values.size());
        }
        if (!read.Serialized())
        {
            continue;
        }
        MaterializeSerializedResult(gstate, column, entry, lstate.path_readers[serialized.column_id].SerializedPlan(),
                                    serialized.values, serialized.indices, lstate.cached_results[serialized.column_id]);
        serialized_success.insert(serialized.column_id);
    }
    // Whole-entry serialized vectors and object pages must not be mixed:
    // sibling columns need a common logical row offset at every page.
    bool object_required = false;
    bool has_data = false;
    const rootlake::ReadResult* sibling = nullptr;
    for (const auto col_idx : lstate.projected_relation_columns)
    {
        if (serialized_success.find(col_idx) == serialized_success.end())
        {
            object_required = true;
            break;
        }
        const auto& result = lstate.cached_results[col_idx];
        if (sibling && (result.size() != sibling->size() || result.vector_names != sibling->vector_names ||
                        result.flat_indices != sibling->flat_indices))
        {
            if (bind_data.root_access.reader_mode == rootlake::RootReaderMode::SERIALIZED)
            {
                throw IOException("serialized sibling columns have different collection shapes for ROOT relation at "
                                  "entry " +
                                  std::to_string(entry));
            }
            object_required = true;
            break;
        }
        sibling = &result;
        has_data = has_data || !result.empty();
    }
    if (lstate.projected_relation_columns.empty() && lstate.has_container_columns)
    {
        object_required = serialized_success.empty();
        if (!object_required)
        {
            has_data = !lstate.cached_results[*serialized_success.begin()].empty();
        }
    }
    if (object_required)
    {
        for (auto& reader : lstate.path_readers)
        {
            reader.EndObjectEntry();
        }
        // Index-only scans use one semantic value path to establish row geometry.
        idx_t representative = DConstants::INVALID_INDEX;
        if (!lstate.projected_relation_columns.empty())
        {
            representative = lstate.projected_relation_columns.front();
        }
        else if (lstate.has_container_columns)
        {
            for (idx_t i = 0; i < bind_data.columns.size(); ++i)
            {
                const auto& col = bind_data.columns[i];
                if (!col.levels.empty() && !col.is_virtual_index && col.name != "entry_id")
                {
                    representative = i;
                    break;
                }
            }
        }
        if (representative != DConstants::INVALID_INDEX)
        {
            const auto& root_class = bind_data.columns[representative].root_class_name;
            auto it = lstate.root_readers.find(root_class);
            if (it != lstate.root_readers.end() && entry < static_cast<uint64_t>(it->second.Tree()->GetEntries()))
            {
                void* object = it->second.Read(entry);
                gstate.object_fallback_entries.fetch_add(1);
                if (object)
                {
                    if (lstate.projected_relation_columns.empty())
                    {
                        lstate.path_readers[representative].BeginObjectEntry(object, entry_id);
                    }
                    else
                    {
                        for (const auto col_idx : lstate.projected_relation_columns)
                        {
                            lstate.path_readers[col_idx].BeginObjectEntry(object, entry_id);
                        }
                    }
                }
            }
        }
        lstate.cursor_entry_active = true;
        has_data = ReadCursorPage(bind_data, gstate, lstate);
    }
    if (!has_data && lstate.has_container_columns)
    {
        lstate.cursor_entry_active = false;
        for (auto& reader : lstate.path_readers)
        {
            reader.EndObjectEntry();
        }
        // An empty collection has no flattened rows. For scalar relations,
        // however, a projection of entry_id alone still has one row per event.
        lstate.local_current_row++;
        return CacheResult::CONTINUE_LOOP;
    }
    lstate.current_entry = entry;
    lstate.current_elem_idx = 0;
    lstate.has_cached_entry = true;
    return CacheResult::CACHED;
}

} // namespace duckdb::rootlake::direct::execution
