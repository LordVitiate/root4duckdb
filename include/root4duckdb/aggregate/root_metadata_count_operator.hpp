#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_METADATA_COUNT_OPERATOR_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_METADATA_COUNT_OPERATOR_HPP

#include "duckdb/execution/physical_operator.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"

namespace duckdb::rootlake
{
class PhysicalRootMetadataCount final : public PhysicalOperator
{
  public:
    PhysicalRootMetadataCount(PhysicalPlan& plan, unique_ptr<FunctionData> bind_data);
    string GetName() const override;
    InsertionOrderPreservingMap<string> ParamsToString() const override;
    bool IsSource() const override;

  protected:
    SourceResultType GetDataInternal(ExecutionContext& context, DataChunk& output,
                                     OperatorSourceInput& input) const override;

  private:
    unique_ptr<FunctionData> bind_data;
};
}

#endif
