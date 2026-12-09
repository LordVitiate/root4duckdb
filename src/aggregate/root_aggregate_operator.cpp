#include "root4duckdb/aggregate/root_aggregate_operator.hpp"
#include "root4duckdb/aggregate/root_aggregate_state.hpp"

namespace duckdb::rootlake
{

PhysicalRootAggregate::PhysicalRootAggregate(PhysicalPlan& plan, vector<LogicalType> types_p,
                                             vector<unique_ptr<Expression>> aggregates_p, vector<string> group_names_p,
                                             idx_t group_bound,
                                             idx_t hash_bytes_p, idx_t memory_budget_p)
    : PhysicalOperator(plan, PhysicalOperatorType::EXTENSION, std::move(types_p), group_bound),
      aggregates(std::move(aggregates_p)), group_names(std::move(group_names_p)), hash_bytes(hash_bytes_p),
      memory_budget(memory_budget_p)
{
}

string PhysicalRootAggregate::GetName() const
{
    return "ROOT_STRUCTURAL_AGGREGATE";
}

InsertionOrderPreservingMap<string> PhysicalRootAggregate::ParamsToString() const
{
    InsertionOrderPreservingMap<string> result;
    string groups;
    for (const auto& name : group_names)
    {
        if (!groups.empty())
        {
            groups += "\n";
        }
        groups += name;
    }
    result["Groups"] = std::move(groups);
    result["ROOT group upper bound"] = std::to_string(estimated_cardinality);
    result["ROOT hash state bytes estimate"] = std::to_string(hash_bytes);
    result["ROOT hash budget bytes"] = std::to_string(memory_budget);
    result["ROOT state slots per worker"] = std::to_string(STANDARD_VECTOR_SIZE + 1);
    return result;
}

unique_ptr<OperatorState> PhysicalRootAggregate::GetOperatorState(ExecutionContext& context) const
{
    return make_uniq<RootAggregateState>(context.client, aggregates, children[0].get().GetTypes(), group_names.size());
}

OperatorResultType PhysicalRootAggregate::Execute(ExecutionContext&, DataChunk& input, DataChunk& output,
                                                   GlobalOperatorState&, OperatorState& state) const
{
    state.Cast<RootAggregateState>().Consume(input, output);
    return OperatorResultType::NEED_MORE_INPUT;
}

OperatorFinalizeResultType PhysicalRootAggregate::FinalExecute(ExecutionContext&, DataChunk& output,
                                                                GlobalOperatorState&, OperatorState& state) const
{
    state.Cast<RootAggregateState>().Flush(output);
    return OperatorFinalizeResultType::FINISHED;
}

bool PhysicalRootAggregate::ParallelOperator() const
{
    return true;
}

bool PhysicalRootAggregate::RequiresFinalExecute() const
{
    return true;
}

OrderPreservationType PhysicalRootAggregate::OperatorOrder() const
{
    return OrderPreservationType::NO_ORDER;
}

} // namespace duckdb::rootlake
