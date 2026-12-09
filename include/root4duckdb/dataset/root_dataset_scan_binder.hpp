#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_BINDER_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_BINDER_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake
{

class DatasetScanBinder final
{
  public:
    unique_ptr<FunctionData> Bind(ClientContext& context, TableFunctionBindInput& input,
                                  vector<LogicalType>& return_types, vector<string>& return_names) const;
};

} // namespace duckdb::rootlake

#endif
