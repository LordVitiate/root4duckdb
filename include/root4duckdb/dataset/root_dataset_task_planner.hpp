#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_TASK_PLANNER_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_TASK_PLANNER_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake
{

struct DatasetBindData;
struct DatasetGlobalState;

class DatasetTaskPlanner final
{
  public:
    void Plan(ClientContext& context, const DatasetBindData& bind, DatasetGlobalState& global,
              optional_ptr<TableFilterSet> filters) const;
    static bool SupportsMetadataCount(const DatasetBindData& bind);
    void PlanMetadataCount(ClientContext& context, const DatasetBindData& bind, DatasetGlobalState& global) const;

  private:
    void ValidateFreshIndex(ClientContext& context, const DatasetBindData& bind) const;
    void BuildFileTaskGroups(const DatasetBindData& bind, DatasetGlobalState& global) const;
};

} // namespace duckdb::rootlake

#endif
