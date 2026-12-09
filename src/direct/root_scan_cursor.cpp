#include "root4duckdb/direct/root_scan_cursor.hpp"

#include "root4duckdb/direct/root_scan_serialized_result.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "duckdb/common/exception.hpp"

#include <string>

namespace duckdb::rootlake::direct::execution
{

bool ReadCursorPage(const RootScanBindData& bind_data, RootScanGlobalState& gstate, RootScanLocalState& lstate)
{
    lstate.cached_index_sources.clear();
    lstate.cached_results.resize(lstate.path_readers.size());
    if (!lstate.multi_numeric_page_state_indices.empty())
    {
        const rootlake::ReadResult* reference = nullptr;
        bool has_data = false;
        bool has_more = false;
        rootlake::RootNumericPageSource first_source = rootlake::RootNumericPageSource::NONE;
        for (const auto state_index : lstate.multi_numeric_page_state_indices)
        {
            auto& state = lstate.serialized_columns[state_index];
            auto& reader = lstate.path_readers[state.column_id];
            const auto source = reader.ReadNumericPage(STANDARD_VECTOR_SIZE, state.values, state.indices);
            RecordDirectSerializedCounters(gstate, state, reader);
            has_more = has_more || reader.HasNumericPage();
            if (reference && (source != first_source || state.values.size() != reference->size() ||
                              state.indices != reference->flat_indices))
            {
                if (!lstate.multi_numeric_page_emitted &&
                    bind_data.root_access.reader_mode != rootlake::RootReaderMode::SERIALIZED)
                {
                    lstate.multi_numeric_shape_mismatch = true;
                    lstate.cursor_has_more = false;
                    return false;
                }
                throw IOException("serialized ROOT sibling numeric pages have mismatched structural coordinates "
                                  "at entry " +
                                  std::to_string(lstate.local_current_row));
            }
            auto& result = lstate.cached_results[state.column_id];
            result.Clear();
            if (source == rootlake::RootNumericPageSource::SERIALIZED)
            {
                MaterializeSerializedResult(gstate, bind_data.columns[state.column_id], lstate.local_current_row,
                                            reader.SerializedPlan(), state.values, state.indices, result);
                gstate.serialized_page_calls.fetch_add(1);
                gstate.serialized_values.fetch_add(lstate.cached_results[state.column_id].size());
                has_data = has_data || !result.empty();
            }
            else if (source != rootlake::RootNumericPageSource::NONE)
            {
                throw IOException("a synchronized serialized ROOT page unexpectedly switched to object mode");
            }
            if (!reference)
            {
                reference = &result;
                first_source = source;
            }
        }
        lstate.cursor_has_more = has_more;
        if (has_data)
        {
            lstate.multi_numeric_page_emitted = true;
            gstate.serialized_multi_column_pages.fetch_add(1);
        }
        return has_data;
    }
    if (lstate.numeric_page_column != DConstants::INVALID_INDEX)
    {
        auto& state = lstate.serialized_columns.front();
        const auto col_idx = lstate.numeric_page_column;
        auto& reader = lstate.path_readers[col_idx];
        const auto source = reader.ReadNumericPage(STANDARD_VECTOR_SIZE, state.values, state.indices);
        RecordDirectSerializedCounters(gstate, state, reader);
        lstate.cursor_has_more = reader.HasNumericPage();
        if (source == rootlake::RootNumericPageSource::NONE)
        {
            return false;
        }
        MaterializeSerializedResult(gstate, bind_data.columns[col_idx], lstate.local_current_row,
                                    reader.SerializedPlan(), state.values, state.indices,
                                    lstate.cached_results[col_idx]);
        if (source == rootlake::RootNumericPageSource::SERIALIZED)
        {
            gstate.serialized_page_calls.fetch_add(1);
            gstate.serialized_values.fetch_add(lstate.cached_results[state.column_id].size());
        }
        return !lstate.cached_results[col_idx].empty();
    }
    bool has_data = false;
    bool has_more = false;
    for (idx_t i = 0; i < lstate.path_readers.size(); ++i)
    {
        auto& result = lstate.cached_results[i];
        result.Clear();
        auto& reader = lstate.path_readers[i];
        if (reader.HasObjectPage())
        {
            reader.ReadObjectPage(STANDARD_VECTOR_SIZE, result);
        }
        has_data = has_data || !result.empty();
        has_more = has_more || reader.HasObjectPage();
    }
    lstate.cursor_has_more = has_more;
    return has_data;
}

void EndEntryCursors(RootScanLocalState& lstate)
{
    for (const auto state_index : lstate.multi_numeric_page_state_indices)
    {
        const auto column_id = lstate.serialized_columns[state_index].column_id;
        lstate.path_readers[column_id].EndNumericPage();
    }
    lstate.multi_numeric_page_state_indices.clear();
    lstate.multi_numeric_page_emitted = false;
    lstate.multi_numeric_shape_mismatch = false;
    if (lstate.numeric_page_column != DConstants::INVALID_INDEX)
    {
        lstate.path_readers[lstate.numeric_page_column].EndNumericPage();
        lstate.numeric_page_column = DConstants::INVALID_INDEX;
    }
    for (auto& reader : lstate.path_readers)
    {
        reader.EndObjectEntry();
    }
    lstate.cursor_entry_active = false;
    lstate.cursor_has_more = false;
}

} // namespace duckdb::rootlake::direct::execution
