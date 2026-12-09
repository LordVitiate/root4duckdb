#ifndef ROOT4DUCKDB_DATASET_ROOT_STRUCTURAL_LINEAGE_HPP
#define ROOT4DUCKDB_DATASET_ROOT_STRUCTURAL_LINEAGE_HPP

#include "duckdb/common/common.hpp"

namespace duckdb
{
class LogicalOperator;
struct ColumnBinding;

namespace rootlake
{
struct DatasetBindData;

struct RootStructuralColumn
{
    DatasetBindData* left = nullptr;
    DatasetBindData* right = nullptr;
    idx_t level = 0;
};

bool ResolveRootStructuralColumn(LogicalOperator& op, const ColumnBinding& binding, RootStructuralColumn& result);

} // namespace rootlake
} // namespace duckdb

#endif
