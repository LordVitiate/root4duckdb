#include "root4duckdb/dataset/root_dataset_materialization.hpp"
#include "root4duckdb/reader/root_numeric_writer.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"

#include <algorithm>
#include <limits>

namespace duckdb::rootlake::dataset_materialization
{

void EmitProjectedRow(const DatasetBindData& bind, const DatasetGlobalState& global,
                                           DataChunk& output, idx_t output_row, uint64_t event_fk,
                                           const std::string& source_id, uint64_t entry_id,
                                           const RootPrimitiveValue& numeric_value,
                                           const int32_t* indices, idx_t index_count)
{
    for (idx_t output_col = 0; output_col < global.output_column_ids.size(); ++output_col)
    {
        const auto full_col = global.output_column_ids[output_col];
        auto& vector = output.data[output_col];
        if (full_col == COLUMN_IDENTIFIER_EMPTY)
        {
            // DuckDB requests a dummy column for COUNT(*); only the chunk cardinality matters.
            FlatVector::ValidityMutable(vector).SetInvalid(output_row);
        }
        else if (full_col == COLUMN_IDENTIFIER_ROW_ID || full_col == 0)
        {
            FlatVector::GetDataMutable<uint64_t>(vector)[output_row] = event_fk;
            FlatVector::ValidityMutable(vector).SetValid(output_row);
        }
        else if (full_col >= 1 && static_cast<idx_t>(full_col) < bind.value_column)
        {
            const idx_t index_position = static_cast<idx_t>(full_col) - 1;
            if (indices && index_position < index_count)
            {
                FlatVector::GetDataMutable<int32_t>(vector)[output_row] = indices[index_position];
                FlatVector::ValidityMutable(vector).SetValid(output_row);
            }
            else
            {
                FlatVector::ValidityMutable(vector).SetInvalid(output_row);
            }
        }
        else if (static_cast<idx_t>(full_col) == bind.value_column)
        {
            if (!WriteNumericValue(vector, output_row, numeric_value))
            {
                throw NotImplementedException("Unsupported ROOT dataset output type " + bind.value_type.ToString());
            }
        }
        else if (static_cast<idx_t>(full_col) == bind.source_id_column)
        {
            FlatVector::GetDataMutable<string_t>(vector)[output_row] = StringVector::AddString(vector, source_id);
            FlatVector::ValidityMutable(vector).SetValid(output_row);
        }
        else if (static_cast<idx_t>(full_col) == bind.entry_id_column)
        {
            FlatVector::GetDataMutable<uint64_t>(vector)[output_row] = entry_id;
            FlatVector::ValidityMutable(vector).SetValid(output_row);
        }
        else
        {
            FlatVector::ValidityMutable(vector).SetInvalid(output_row);
        }
    }
}

idx_t ReserveOutputRows(DatasetGlobalState& global, idx_t requested)
{
    if (requested == 0 || global.stop_requested.load(std::memory_order_relaxed))
    {
        return 0;
    }
    if (global.row_limit == std::numeric_limits<uint64_t>::max())
    {
        global.emitted_rows.fetch_add(requested, std::memory_order_relaxed);
        return requested;
    }
    auto current = global.emitted_rows.load(std::memory_order_relaxed);
    while (current < global.row_limit)
    {
        const auto remaining = global.row_limit - current;
        const auto granted = static_cast<uint64_t>(std::min<uint64_t>(remaining, requested));
        if (global.emitted_rows.compare_exchange_weak(current, current + granted, std::memory_order_relaxed))
        {
            if (current + granted >= global.row_limit)
            {
                global.stop_requested.store(true, std::memory_order_relaxed);
            }
            return static_cast<idx_t>(granted);
        }
    }
    global.stop_requested.store(true, std::memory_order_relaxed);
    return 0;
}

} // namespace duckdb::rootlake::dataset_materialization
