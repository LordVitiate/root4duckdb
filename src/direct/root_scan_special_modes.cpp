#include "root4duckdb/direct/root_scan_special_modes.hpp"
#include "root4duckdb/direct/root_scan_entry.hpp"
#include "root4duckdb/histogram/root_histogram_materializer.hpp"
#include "root4duckdb/reader/root_scalar_actual.hpp"

#include "duckdb/common/exception.hpp"

#include <mutex>
#include <vector>

namespace duckdb::rootlake::direct::execution
{

void ProcessHistogramMode(ClientContext& context, const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                          RootScanLocalState& lstate, DataChunk& output)
{
    const auto* histogram_mode = bind_data.HistogramMode();
    if (!histogram_mode || !histogram_mode->object)
    {
        throw InternalException("ROOT histogram object is unavailable");
    }
    idx_t output_count = 0;
    const rootlake::RootHistogramMaterializer materializer;
    std::vector<rootlake::RootScalarActual> row_values;
    while (output_count < STANDARD_VECTOR_SIZE)
    {
        if (lstate.local_current_row >= lstate.local_end_row)
        {
            if (!ClaimEntryBatch(gstate, lstate))
            {
                break;
            }
        }
        const auto row = lstate.local_current_row++;
        materializer.MaterializeRow(histogram_mode->binding, *histogram_mode->object, row, row_values);
        if (gstate.filters && !EvaluateRootScanFilters(context, lstate.filter_evaluator, *gstate.filters,
                                                        gstate.scan_column_ids, [&](idx_t column)
        {
            if (column == COLUMN_IDENTIFIER_ROW_ID)
            {
                return RootScalarActual::Unsigned(row, LogicalType(LogicalTypeId::UBIGINT));
            }
            return column < row_values.size() ? row_values[column] : RootScalarActual::Null(LogicalType::SQLNULL);
        }))
        {
            continue;
        }
        for (idx_t output_index = 0; output_index < gstate.output_column_ids.size(); ++output_index)
        {
            const auto column = gstate.output_column_ids[output_index];
            auto& vector = output.data[output_index];
            if (column == COLUMN_IDENTIFIER_ROW_ID)
            {
                FlatVector::GetDataMutable<int64_t>(vector)[output_count] = static_cast<int64_t>(row);
                FlatVector::ValidityMutable(vector).SetValid(output_count);
            }
            else if (column < row_values.size())
            {
                materializer.WriteActual(vector, output_count, row_values[column]);
            }
            else
            {
                FlatVector::ValidityMutable(vector).SetInvalid(output_count);
            }
        }
        ++output_count;
    }
    output.SetCardinalityUnsafe(output_count);
}

void ProcessBrowseMode(ClientContext& context, const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                       RootScanLocalState& lstate, DataChunk& output)
{
    const auto* browse_mode = bind_data.BrowseMode();
    if (!browse_mode)
    {
        throw InternalException("read_root browse execution has no browse plan");
    }
    const auto& children = browse_mode->children;
    const std::lock_guard<std::mutex> lock(gstate.coordination_mutex);
    const size_t start = gstate.browse_offset;
    if (start >= children.size())
    {
        output.SetCardinalityUnsafe(0);
        return;
    }
    size_t count = 0;
    size_t i = start;
    for (; i < children.size() && count < STANDARD_VECTOR_SIZE; ++i)
    {
        if (gstate.filters && !EvaluateRootScanFilters(context, lstate.filter_evaluator, *gstate.filters,
                                                        gstate.scan_column_ids, [&](idx_t column)
        {
            return column == COLUMN_IDENTIFIER_ROW_ID ? RootScalarActual::Event(i)
                 : column == 0 ? RootScalarActual::String(children[i]) : RootScalarActual::Null(LogicalType::SQLNULL);
        }))
        {
            continue;
        }
        for (idx_t output_index = 0; output_index < gstate.output_column_ids.size(); ++output_index)
        {
            auto& vector = output.data[output_index];
            const auto column = gstate.output_column_ids[output_index];
            if (column == 0)
            {
                FlatVector::GetDataMutable<string_t>(vector)[count] = StringVector::AddString(vector, children[i]);
                FlatVector::ValidityMutable(vector).SetValid(count);
            }
            else if (column == COLUMN_IDENTIFIER_ROW_ID)
            {
                FlatVector::GetDataMutable<int64_t>(vector)[count] = static_cast<int64_t>(i);
                FlatVector::ValidityMutable(vector).SetValid(count);
            }
            else
            {
                FlatVector::ValidityMutable(vector).SetInvalid(count);
            }
        }
        ++count;
    }
    gstate.browse_offset = i;
    output.SetCardinalityUnsafe(count);
}

} // namespace duckdb::rootlake::direct::execution
