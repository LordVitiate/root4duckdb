#ifndef ROOT4DUCKDB_READER_ROOT_OFFSET_VALUE_READER_HPP
#define ROOT4DUCKDB_READER_ROOT_OFFSET_VALUE_READER_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"

namespace duckdb::rootlake
{

/// Traverses materialized ROOT objects using resolved offsets.
class OffsetValueReader
{
  public:
    /// Collects exact primitive values and flat indices without creating per-value rows.
    static void CollectTypedFlat(void* root_object, const std::vector<PathLevel>& levels, idx_t index_depth,
                                 int64_t max_values, RootNumericBuffer& values,
                                 std::vector<int32_t>& flat_indices, const SelectionSpanSet* selection = nullptr,
                                 uint64_t* traversed_values = nullptr);
    /// Collects the mixed direct-scan row representation.
    static void CollectDirect(void* root_object, const std::vector<PathLevel>& levels, int64_t max_values,
                              int64_t entry_id, ReadResult& out);
};

} // namespace duckdb::rootlake

#endif
