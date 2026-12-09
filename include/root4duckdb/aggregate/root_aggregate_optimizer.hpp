#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_OPTIMIZER_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_OPTIMIZER_HPP

#include "duckdb/planner/logical_operator.hpp"

namespace duckdb::rootlake
{
void OptimizeRootAggregates(ClientContext& context, unique_ptr<LogicalOperator>& plan);
}

#endif
