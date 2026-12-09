#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_OPERATOR_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_OPERATOR_HPP

#include "duckdb/execution/physical_operator.hpp"
#include "duckdb/planner/expression.hpp"

namespace duckdb::rootlake
{

class PhysicalRootAggregate final : public PhysicalOperator
{
  public:
    PhysicalRootAggregate(PhysicalPlan& plan, vector<LogicalType> types,
                          vector<unique_ptr<Expression>> aggregates, vector<string> group_names, idx_t group_bound,
                          idx_t hash_bytes, idx_t memory_budget);
    string GetName() const override;
    InsertionOrderPreservingMap<string> ParamsToString() const override;
    unique_ptr<OperatorState> GetOperatorState(ExecutionContext& context) const override;
    OperatorResultType Execute(ExecutionContext& context, DataChunk& input, DataChunk& output,
                               GlobalOperatorState& global, OperatorState& state) const override;
    OperatorFinalizeResultType FinalExecute(ExecutionContext& context, DataChunk& output,
                                            GlobalOperatorState& global, OperatorState& state) const override;
    bool ParallelOperator() const override;
    bool RequiresFinalExecute() const override;
    OrderPreservationType OperatorOrder() const override;

  private:
    vector<unique_ptr<Expression>> aggregates;
    vector<string> group_names;
    idx_t hash_bytes;
    idx_t memory_budget;
};

}

#endif
