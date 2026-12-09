#include "root4duckdb/dataset/root_structural_lineage.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/join/root_join.hpp"
#include "duckdb/planner/expression/bound_columnref_expression.hpp"
#include "duckdb/planner/operator/logical_get.hpp"
#include "duckdb/planner/operator/logical_projection.hpp"

#include <algorithm>

namespace duckdb::rootlake
{

bool ResolveRootStructuralColumn(LogicalOperator& op, const ColumnBinding& binding, RootStructuralColumn& result)
{
    if (op.type == LogicalOperatorType::LOGICAL_PROJECTION && op.children.size() == 1)
    {
        const auto& projection = op.Cast<LogicalProjection>();
        if (binding.table_index != projection.table_index || !binding.column_index.IsValid() ||
            binding.column_index.GetIndex() >= projection.expressions.size())
        {
            return false;
        }
        const auto& expr = *projection.expressions[binding.column_index.GetIndex()];
        return expr.GetExpressionClass() == ExpressionClass::BOUND_COLUMN_REF &&
               ResolveRootStructuralColumn(*op.children[0], expr.Cast<BoundColumnRefExpression>().Binding(), result);
    }
    if (op.type == LogicalOperatorType::LOGICAL_FILTER && op.children.size() == 1)
    {
        const auto bindings = op.GetColumnBindings();
        return std::find(bindings.begin(), bindings.end(), binding) != bindings.end() &&
               ResolveRootStructuralColumn(*op.children[0], binding, result);
    }
    if (op.type == LogicalOperatorType::LOGICAL_GET && op.children.empty())
    {
        auto& scan = op.Cast<LogicalGet>();
        if (scan.function.GetName() != "read_root_dataset" || !scan.bind_data ||
            scan.has_pushed_projection || scan.extra_info.sample_options ||
            !scan.scan_partition_indices.empty() || scan.row_group_order_options ||
            scan.source_ordinality != OrdinalityType::WITHOUT_ORDINALITY ||
            binding.table_index != scan.table_index || !binding.column_index.IsValid() ||
            binding.column_index.GetIndex() >= scan.GetColumnIds().size())
        {
            return false;
        }
        const auto& column = scan.GetColumnIds()[binding.column_index];
        const auto& bind = scan.bind_data->Cast<DatasetBindData>();
        if (column.IsVirtualColumn() || !column.HasPrimaryIndex() ||
            column.GetPrimaryIndex() >= bind.value_column)
        {
            return false;
        }
        result.left = &scan.bind_data->Cast<DatasetBindData>();
        result.right = nullptr;
        result.level = column.GetPrimaryIndex();
        return true;
    }
    return RootJoinStructuralColumn(op, binding, result);
}

} // namespace duckdb::rootlake
