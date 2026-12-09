#include "root4duckdb/direct/root_scan_primitive_tree_mode.hpp"

#include "root4duckdb/direct/root_scan_entry.hpp"
#include "root4duckdb/direct/root_scan_cached_mode.hpp"
#include "root4duckdb/reader/root_numeric_writer.hpp"
#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/reader/root_primitive_memory.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include <cstring>

namespace duckdb::rootlake::direct::execution
{
namespace
{
std::string ReadLeafString(TLeaf& leaf)
{
    const auto* value = static_cast<const char*>(leaf.GetValuePointer());
    const auto capacity = leaf.GetLenStatic();
    if (!value || capacity <= 0)
    {
        throw IOException("ROOT TLeafC has no valid string buffer");
    }
    const auto* end = static_cast<const char*>(std::memchr(value, '\0', static_cast<size_t>(capacity)));
    if (!end)
    {
        throw IOException("ROOT TLeafC string is not terminated");
    }
    return std::string(value, end);
}
} // namespace

bool PassesPrimitiveTreeFilters(ClientContext& context, const RootScanBindData& bind_data,
                                const RootScanGlobalState& gstate, RootScanLocalState& lstate, uint64_t entry)
{
    return EvaluateRootRowFilters(context, lstate.filter_evaluator, gstate.element_filters,
                                   [&](idx_t column_index)
    {
        auto actual = rootlake::RootScalarActual::Null(LogicalType::SQLNULL);
        if (column_index == 0 || column_index == COLUMN_IDENTIFIER_ROW_ID)
        {
            actual = rootlake::RootScalarActual::Signed(static_cast<int64_t>(entry));
        }
        else if (column_index == bind_data.source_id_column)
        {
            actual = rootlake::RootScalarActual::Event(lstate.file_task.source_id);
        }
        else if (column_index == bind_data.source_path_column)
        {
            actual = rootlake::RootScalarActual::String(lstate.file_task.path);
        }
        else if (column_index < bind_data.columns.size() && column_index < lstate.primitive_tree_leaves.size())
        {
            const auto& column = bind_data.columns[column_index];
            auto* leaf = lstate.primitive_tree_leaves[column_index];
            if (leaf && column.is_string)
            {
                actual = rootlake::RootScalarActual::String(ReadLeafString(*leaf));
            }
            else if (leaf && leaf->GetValuePointer())
            {
                const auto value =
                    rootlake::ReadPrimitiveValue(leaf->GetValuePointer(), column.levels.back().memory_kind);
                const auto& logical_type = column.logical_type;
                switch (value.kind)
                {
                case rootlake::RootPrimitiveKind ::SIGNED:
                    actual = rootlake::RootScalarActual ::Signed(value.signed_value, logical_type);
                    break;
                case rootlake::RootPrimitiveKind ::UNSIGNED:
                    actual = rootlake::RootScalarActual ::Unsigned(value.unsigned_value, logical_type);
                    break;
                case rootlake::RootPrimitiveKind ::FLOATING:
                    actual = rootlake::RootScalarActual ::Numeric(logical_type, value.floating_value);
                    break;
                }
            }
        }
        return actual;
    });
}

void ProcessPrimitiveTree(ClientContext& context, const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                          RootScanLocalState& lstate, DataChunk& output)
{
    auto* tree = lstate.root_file.GetTTree();
    if (!tree)
    {
        output.SetCardinalityUnsafe(0);
        return;
    }
    idx_t output_count = 0;
    while (output_count < STANDARD_VECTOR_SIZE)
    {
        context.InterruptCheck();
        if (lstate.local_current_row - lstate.progress_reported_row >= 1024)
        {
            FlushEntryProgress(gstate, lstate);
        }
        if (lstate.local_current_row >= lstate.local_end_row)
        {
            if (gstate.file_scheduler)
            {
                break;
            }
            if (!ClaimEntryBatch(gstate, lstate))
            {
                break;
            }
        }
        if (!AdvanceSelectedEntry(gstate, lstate))
        {
            continue;
        }
        const auto entry = lstate.local_current_row++;
        if (!PassesCachedFilters(context, bind_data, gstate, lstate, entry, 0, true))
        {
            continue;
        }
        lstate.PrefetchEntry(gstate, entry, lstate.local_end_row);
        if (lstate.primitive_tree_requires_read)
        {
            for (auto* branch : lstate.primitive_tree_branches)
            {
                if (!branch)
                {
                    continue;
                }
                const auto bytes = branch->GetEntry(static_cast<Long64_t>(entry), 1);
                if (bytes < 0 || (bytes == 0 && !dynamic_cast<TLeafC*>(branch->GetLeaf(branch->GetName()))))
                {
                    throw IOException("ROOT TBranch::GetEntry failed in " + lstate.file_task.path + " at entry " +
                                      std::to_string(entry));
                }
            }
        }
        if (!PassesPrimitiveTreeFilters(context, bind_data, gstate, lstate, entry))
        {
            continue;
        }
        for (idx_t output_index = 0; output_index < gstate.output_column_ids.size(); ++output_index)
        {
            const auto column_index = gstate.output_column_ids[output_index];
            auto& vector = output.data[output_index];
            if (column_index == 0 || column_index == COLUMN_IDENTIFIER_ROW_ID)
            {
                FlatVector::GetDataMutable<int64_t>(vector)[output_count] = static_cast<int64_t>(entry);
                FlatVector::ValidityMutable(vector).SetValid(output_count);
                continue;
            }
            if (column_index == bind_data.source_id_column)
            {
                FlatVector::GetDataMutable<uint64_t>(vector)[output_count] = lstate.file_task.source_id;
                FlatVector::ValidityMutable(vector).SetValid(output_count);
                continue;
            }
            if (column_index == bind_data.source_path_column)
            {
                FlatVector::GetDataMutable<string_t>(vector)[output_count] =
                    StringVector::AddString(vector, lstate.file_task.path);
                FlatVector::ValidityMutable(vector).SetValid(output_count);
                continue;
            }
            if (column_index >= bind_data.columns.size() || column_index >= lstate.primitive_tree_leaves.size())
            {
                FlatVector::ValidityMutable(vector).SetInvalid(output_count);
                continue;
            }
            auto* leaf = lstate.primitive_tree_leaves[column_index];
            const auto& column = bind_data.columns[column_index];
            if (!leaf || !leaf->GetValuePointer())
            {
                FlatVector::ValidityMutable(vector).SetInvalid(output_count);
                continue;
            }
            if (column.is_string)
            {
                FlatVector::GetDataMutable<string_t>(vector)[output_count] =
                    StringVector::AddString(vector, ReadLeafString(*leaf));
                FlatVector::ValidityMutable(vector).SetValid(output_count);
                continue;
            }
            const auto value = rootlake::ReadPrimitiveValue(leaf->GetValuePointer(), column.levels.back().memory_kind);
            WriteNumericValue(vector, output_count, value);
        }
        ++output_count;
    }
    output.SetCardinalityUnsafe(output_count);
}

} // namespace duckdb::rootlake::direct::execution
