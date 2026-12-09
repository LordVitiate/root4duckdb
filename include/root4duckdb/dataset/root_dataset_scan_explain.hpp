#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_EXPLAIN_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_EXPLAIN_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake
{

class DatasetScanExplain final
{
  public:
    InsertionOrderPreservingMap<string> Bound(TableFunctionToStringInput& input) const;
    InsertionOrderPreservingMap<string> Running(TableFunctionGetMetricsInput& input) const;
};

} // namespace duckdb::rootlake

#endif
