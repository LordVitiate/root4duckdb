#include "root4duckdb/aggregate/root_metadata_count_logical.hpp"
#include "root4duckdb/aggregate/root_metadata_count_operator.hpp"
#include "duckdb/execution/physical_plan_generator.hpp"

namespace duckdb::rootlake
{
LogicalRootMetadataCount::LogicalRootMetadataCount(LogicalAggregate& aggregate, const DatasetBindData& bind)
    : bindings(aggregate.GetColumnBindings()), table_indexes(aggregate.GetTableIndex()), bind_data(bind.Copy())
{
    SetEstimatedCardinality(1);
}

vector<ColumnBinding> LogicalRootMetadataCount::GetColumnBindings()
{
    return bindings;
}

vector<TableIndex> LogicalRootMetadataCount::GetTableIndex() const
{
    return table_indexes;
}

string LogicalRootMetadataCount::GetName() const
{
    return identity;
}

bool LogicalRootMetadataCount::SupportSerialization() const
{
    return false;
}

optional_ptr<const string> LogicalRootMetadataCount::GetTypeBindingVerificationIdentifier() const noexcept
{
    return &identity;
}

void LogicalRootMetadataCount::ResolveTypes()
{
    types = {LogicalType::BIGINT};
}

PhysicalOperator& LogicalRootMetadataCount::CreatePlan(ClientContext&, PhysicalPlanGenerator& planner)
{
    return planner.Make<PhysicalRootMetadataCount>(bind_data->Copy());
}
}
