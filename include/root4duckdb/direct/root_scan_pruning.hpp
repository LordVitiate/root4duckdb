#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_PRUNING_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_PRUNING_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb
{
class Expression;
class LogicalGet;
}

namespace duckdb::rootlake::direct
{

void RootScanCollectPruningHints(ClientContext& context, LogicalGet& get, FunctionData* bind_data,
                                 vector<unique_ptr<Expression>>& filters);

} // namespace duckdb::rootlake::direct

#endif
