#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_EXPLAIN_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_EXPLAIN_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake::direct
{

class RootScanExplain final
{
  public:
    InsertionOrderPreservingMap<string> Bound(TableFunctionToStringInput& input) const;
    InsertionOrderPreservingMap<string> Running(TableFunctionGetMetricsInput& input) const;
};

} // namespace duckdb::rootlake::direct

#endif
