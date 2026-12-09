#ifndef ROOT4DUCKDB_JOIN_ROOT_JOIN_HPP
#define ROOT4DUCKDB_JOIN_ROOT_JOIN_HPP

#include "root4duckdb/join/root_join_bind_data.hpp"

namespace duckdb
{
class ExtensionLoader;
class LogicalOperator;
struct ColumnBinding;

namespace rootlake
{

unique_ptr<GlobalTableFunctionState> RootJoinInit(ClientContext& context, TableFunctionInitInput& input);
unique_ptr<LocalTableFunctionState> RootJoinInitLocal(ExecutionContext&, TableFunctionInitInput&,
                                                    GlobalTableFunctionState*);
void RootJoinScan(ClientContext& context, TableFunctionInput& input, DataChunk& output);
void RootJoinMetrics(TableFunctionGetMetricsInput& input);
void RegisterRootJoinOptimizer(ExtensionLoader& loader);
struct RootStructuralColumn;
bool RootJoinStructuralColumn(LogicalOperator& op, const ColumnBinding& binding, RootStructuralColumn& result);

} // namespace rootlake
} // namespace duckdb

#endif
