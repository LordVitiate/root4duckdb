#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_FILTERS_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_FILTERS_HPP

#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_local_state.hpp"

namespace duckdb::rootlake
{

optional_ptr<const TableFilter> FilterForFullColumn(const DatasetGlobalState& global, column_t full_column);
bool PassesDatasetEntryFilters(ClientContext& context, DatasetLocalState& local, const DatasetBindData& bind,
                               const DatasetGlobalState& global, uint64_t entry_id);
bool PassesDatasetRowFilters(ClientContext& context, DatasetLocalState& local, const DatasetBindData& bind,
                            const DatasetGlobalState& global, uint64_t event_fk, const RootPrimitiveValue& value,
                            const int32_t* indices, idx_t index_count);

} // namespace duckdb::rootlake

#endif
