#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_MATERIALIZATION_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_MATERIALIZATION_HPP

#include "root4duckdb/reader/root_primitive_value.hpp"
#include "duckdb/common/types/data_chunk.hpp"

#include <cstdint>
#include <string>

namespace duckdb::rootlake
{
struct DatasetBindData;
struct DatasetGlobalState;

namespace dataset_materialization
{

void EmitProjectedRow(const DatasetBindData& bind, const DatasetGlobalState& global, DataChunk& output,
                      idx_t output_row, uint64_t event_fk, const std::string& source_id, uint64_t entry_id,
                      const RootPrimitiveValue& numeric_value, const int32_t* indices, idx_t index_count);
idx_t ReserveOutputRows(DatasetGlobalState& global, idx_t requested);

} // namespace dataset_materialization
} // namespace duckdb::rootlake

#endif
