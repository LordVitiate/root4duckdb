#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_STATE_FACTORY_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_STATE_FACTORY_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake
{

class DatasetScanStateFactory final
{
  public:
    unique_ptr<NodeStatistics> Cardinality(const FunctionData* bind_data) const;
    unique_ptr<GlobalTableFunctionState> CreateGlobal(ClientContext& context, TableFunctionInitInput& input) const;
    unique_ptr<LocalTableFunctionState> CreateLocal() const;
};

} // namespace duckdb::rootlake

#endif
