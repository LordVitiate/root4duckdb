#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_LOGICAL_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_AGGREGATE_LOGICAL_HPP

#include "duckdb/planner/operator/logical_extension_operator.hpp"
#include "duckdb/planner/operator/logical_aggregate.hpp"

namespace duckdb::rootlake
{

class LogicalRootAggregate final : public LogicalExtensionOperator
{
  public:
    LogicalRootAggregate(LogicalAggregate& aggregate, idx_t group_bound, idx_t hash_bytes, idx_t memory_budget);
    vector<ColumnBinding> GetColumnBindings() override;
    vector<TableIndex> GetTableIndex() const override;
    string GetName() const override;
    bool SupportSerialization() const override;
    optional_ptr<const string> GetTypeBindingVerificationIdentifier() const noexcept override;
    PhysicalOperator& CreatePlan(ClientContext& context, PhysicalPlanGenerator& planner) override;

  protected:
    void ResolveTypes() override;

  private:
    vector<ColumnBinding> bindings;
    vector<TableIndex> table_indexes;
    vector<LogicalType> output_types;
    vector<string> group_names;
    idx_t group_bound;
    idx_t hash_bytes;
    idx_t memory_budget;
    const string identity = "ROOT_STRUCTURAL_AGGREGATE";
};

}

#endif
