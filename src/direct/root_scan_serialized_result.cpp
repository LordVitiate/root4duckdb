#include "root4duckdb/direct/root_scan_serialized_result.hpp"

#include "root4duckdb/direct/root_scan_entry.hpp"
#include "duckdb/common/exception.hpp"

namespace duckdb::rootlake::direct::execution
{

void RecordDirectSerializedCounters(RootScanGlobalState& global, RootSerializedColumnState& column,
                                    const rootlake::RootPathReader& reader)
{
    const auto& current = reader.SerializedCounters();
    global.serialized_baskets.fetch_add(current.baskets - column.reported_baskets);
    global.serialized_compressed_bytes.fetch_add(current.compressed_bytes - column.reported_compressed_bytes);
    global.serialized_entry_bytes.fetch_add(current.serialized_bytes - column.reported_entry_bytes);
    global.nested_fixed_direct_entries.fetch_add(current.nested_fixed_direct_entries -
                                                 column.reported_nested_fixed_direct);
    global.nested_fixed_scratch_entries.fetch_add(current.nested_fixed_scratch_entries -
                                                  column.reported_nested_fixed_scratch);
    column.reported_baskets = current.baskets;
    column.reported_compressed_bytes = current.compressed_bytes;
    column.reported_entry_bytes = current.serialized_bytes;
    column.reported_nested_fixed_direct = current.nested_fixed_direct_entries;
    column.reported_nested_fixed_scratch = current.nested_fixed_scratch_entries;
}

void MaterializeSerializedResult(RootScanGlobalState& global, const RootScanColumn& column, uint64_t entry,
                                 const rootlake::SerializedReadPlan& plan,
                                 rootlake::RootNumericBuffer& values,
                                 std::vector<int32_t>& flat_indices, rootlake::ReadResult& result)
{
    rootlake::RootAtomicTimingScope timing(global.reader_materialize_timing, global.reader_timing_enabled);
    result.Clear();
    const auto entry_id = CheckedRootEntryId(entry);
    const auto& index_names = column.index_names;
    if (plan.index_depth != 0 && values.size() > flat_indices.max_size() / plan.index_depth)
    {
        throw IOException("serialized ROOT index capacity exceeds supported size");
    }
    const auto expected_indices = values.size() * plan.index_depth;
    if (index_names.size() != plan.index_depth || flat_indices.size() != expected_indices)
    {
        throw InternalException("serialized ROOT index shape differs from bound SQL schema");
    }
    global.numeric_materialized_rows.fetch_add(values.size(), std::memory_order_relaxed);
    result.entry_id = entry_id;
    result.numbers.swap(values);
    result.flat_indices.swap(flat_indices);
    if (!result.empty())
    {
        result.vector_names = index_names;
    }
}

} // namespace duckdb::rootlake::direct::execution
