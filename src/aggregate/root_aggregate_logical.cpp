#include "root4duckdb/aggregate/root_aggregate_logical.hpp"
#include "root4duckdb/aggregate/root_aggregate_operator.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/execution/operator/filter/physical_filter.hpp"
#include "duckdb/execution/physical_plan_generator.hpp"
#include "duckdb/execution/operator/projection/physical_projection.hpp"
#include "duckdb/planner/expression/bound_aggregate_expression.hpp"
#include "duckdb/planner/expression/bound_reference_expression.hpp"

namespace duckdb::rootlake
{
namespace
{

void PreserveLocalAdjacency(PhysicalOperator& op)
{
    if (op.type == PhysicalOperatorType::TABLE_SCAN && op.children.empty())
    {
        return;
    }
    if (op.children.size() != 1 ||
        (op.type != PhysicalOperatorType::PROJECTION && op.type != PhysicalOperatorType::FILTER))
    {
        throw InternalException("ROOT structural aggregate input no longer preserves local entry boundaries");
    }
    if (op.type == PhysicalOperatorType::FILTER)
    {
        // Keep DuckDB's filter evaluation; do not let its unordered cache overtake earlier rows.
        op.Cast<PhysicalFilter>().caching_supported = false;
    }
    PreserveLocalAdjacency(op.children[0].get());
}

} // namespace

LogicalRootAggregate::LogicalRootAggregate(LogicalAggregate& aggregate, idx_t group_bound_p,
                                           idx_t hash_bytes_p, idx_t memory_budget_p)
    : bindings(aggregate.GetColumnBindings()), table_indexes(aggregate.GetTableIndex()),
      output_types(aggregate.types), group_bound(group_bound_p), hash_bytes(hash_bytes_p),
      memory_budget(memory_budget_p)
{
    expressions = std::move(aggregate.expressions);
    for (auto& group : aggregate.groups)
    {
        group_names.push_back(group->GetName().GetIdentifierName());
        expressions.push_back(std::move(group));
    }
    children.push_back(std::move(aggregate.children[0]));
    SetEstimatedCardinality(group_bound);
}

vector<ColumnBinding> LogicalRootAggregate::GetColumnBindings()
{
    return bindings;
}

vector<TableIndex> LogicalRootAggregate::GetTableIndex() const
{
    return table_indexes;
}

string LogicalRootAggregate::GetName() const
{
    return identity;
}

bool LogicalRootAggregate::SupportSerialization() const
{
    return false;
}

optional_ptr<const string> LogicalRootAggregate::GetTypeBindingVerificationIdentifier() const noexcept
{
    return &identity;
}

void LogicalRootAggregate::ResolveTypes()
{
    types = output_types;
}

PhysicalOperator& LogicalRootAggregate::CreatePlan(ClientContext&, PhysicalPlanGenerator& planner)
{
    auto& input = planner.CreatePlan(*children[0]);
    PreserveLocalAdjacency(input);
    vector<unique_ptr<Expression>> payload;
    vector<LogicalType> payload_types;
    const auto aggregate_count = expressions.size() - group_names.size();
    for (idx_t i = aggregate_count; i < expressions.size(); ++i)
    {
        payload_types.push_back(expressions[i]->GetReturnType());
        payload.push_back(std::move(expressions[i]));
    }
    expressions.resize(aggregate_count);
    const auto extract = [&](unique_ptr<Expression>& expression)
    {
        auto ref = make_uniq<BoundReferenceExpression>(expression->GetReturnType(), payload.size());
        payload_types.push_back(expression->GetReturnType());
        payload.push_back(std::move(expression));
        expression = std::move(ref);
    };
    for (auto& expression : expressions)
    {
        auto& aggregate = expression->Cast<BoundAggregateExpression>();
        for (auto& argument : aggregate.GetChildrenMutable())
        {
            extract(argument);
        }
        if (aggregate.GetFilter())
        {
            extract(aggregate.GetFilterMutable());
        }
    }
    auto& projection = planner.Make<PhysicalProjection>(std::move(payload_types), std::move(payload),
                                                        input.estimated_cardinality);
    projection.children.push_back(input);
    auto& physical = planner.Make<PhysicalRootAggregate>(output_types, std::move(expressions),
                                                         std::move(group_names), group_bound,
                                                         hash_bytes, memory_budget);
    physical.children.push_back(projection);
    return physical;
}

} // namespace duckdb::rootlake
