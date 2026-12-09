#ifndef ROOT4DUCKDB_DATASET_ROOT_ENTRY_SELECTION_HPP
#define ROOT4DUCKDB_DATASET_ROOT_ENTRY_SELECTION_HPP

#include "root4duckdb/dataset/root_dataset_scan_types.hpp"

namespace duckdb
{
class ClientContext;

namespace rootlake
{
struct DatasetBindData;
struct DatasetGlobalState;

void BuildPredicateIntersection(ClientContext& context, const DatasetBindData& bind, DatasetGlobalState& global);

} // namespace rootlake
} // namespace duckdb

#endif
