#include "root4duckdb/aggregate/root_metadata_count_operator.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_task_planner.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/vector/flat_vector.hpp"
#include "duckdb/storage/buffer_manager.hpp"

#include <algorithm>
#include <limits>

namespace duckdb::rootlake
{
PhysicalRootMetadataCount::PhysicalRootMetadataCount(PhysicalPlan& plan, unique_ptr<FunctionData> bind_data_p)
    : PhysicalOperator(plan, PhysicalOperatorType::EXTENSION, {LogicalType::BIGINT}, 1),
      bind_data(std::move(bind_data_p))
{
}

string PhysicalRootMetadataCount::GetName() const
{
    return "ROOT_METADATA_COUNT";
}

InsertionOrderPreservingMap<string> PhysicalRootMetadataCount::ParamsToString() const
{
    InsertionOrderPreservingMap<string> result;
    result["ROOT Metadata Count"] = "Exact";
    result["Logical Path"] = bind_data->Cast<DatasetBindData>().logical_path;
    result["Metadata-only Rows"] = "0";
    result["Decoded Values"] = "0";
    result["Coalesced Read Tasks"] = "0";
    result["Opened ROOT Files"] = "0";
    return result;
}

bool PhysicalRootMetadataCount::IsSource() const
{
    return true;
}

SourceResultType PhysicalRootMetadataCount::GetDataInternal(ExecutionContext& context, DataChunk& output,
                                                             OperatorSourceInput&) const
{
    const auto& bind = bind_data->Cast<DatasetBindData>();
    DatasetGlobalState metadata(BufferManager::GetBufferManager(context.client).GetBufferAllocator());
    DatasetTaskPlanner().PlanMetadataCount(context.client, bind, metadata);
    const auto count = std::min(metadata.metadata_total_rows, bind.row_limit);
    if (count > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
    {
        throw OutOfRangeException("ROOT metadata COUNT(*) exceeds BIGINT");
    }
    output.data[0].Append(Value::BIGINT(static_cast<int64_t>(count)));
    output.SetCardinalityUnsafe(1);
    return SourceResultType::FINISHED;
}
}
