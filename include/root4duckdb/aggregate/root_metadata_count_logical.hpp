#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_METADATA_COUNT_LOGICAL_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_METADATA_COUNT_LOGICAL_HPP

#include "duckdb/planner/operator/logical_extension_operator.hpp"
#include "duckdb/planner/operator/logical_aggregate.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"

namespace duckdb::rootlake
{
class LogicalRootMetadataCount final : public LogicalExtensionOperator
{
  public:
    LogicalRootMetadataCount(LogicalAggregate& aggregate, const DatasetBindData& bind);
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
    unique_ptr<FunctionData> bind_data;
    const string identity = "ROOT_METADATA_COUNT";
};
}

#endif
