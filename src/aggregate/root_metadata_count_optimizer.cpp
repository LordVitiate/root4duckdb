#include "root4duckdb/aggregate/root_metadata_count_optimizer.hpp"
#include "root4duckdb/aggregate/root_metadata_count_logical.hpp"
#include "root4duckdb/dataset/root_dataset_task_planner.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/extension/extension_loader.hpp"
#include "duckdb/optimizer/optimizer_extension.hpp"
#include "duckdb/planner/expression/bound_aggregate_expression.hpp"
#include "duckdb/planner/operator/logical_get.hpp"

namespace duckdb::rootlake
{
namespace
{
bool IsCountStar(const Expression& expression)
{
    if (expression.GetExpressionClass() != ExpressionClass::BOUND_AGGREGATE)
    {
        return false;
    }
    const auto& count = expression.Cast<BoundAggregateExpression>();
    const auto& definition = count.Function().GetDefinition();
    return definition && definition->GetCatalogName() == Identifier::SystemCatalog() &&
           count.Function().GetName() == "count_star" && count.GetChildren().empty() &&
           !count.IsDistinct() && !count.GetFilter() && !count.GetOrderBys() &&
           count.StateExportMode() == AggregateStateExportMode::NONE && count.GetReturnType() == LogicalType::BIGINT;
}

void OptimizeCount(unique_ptr<LogicalOperator>& plan)
{
    if (plan->type == LogicalOperatorType::LOGICAL_RECURSIVE_CTE)
    {
        return;
    }
    for (auto& child : plan->children)
    {
        OptimizeCount(child);
    }
    if (plan->type != LogicalOperatorType::LOGICAL_AGGREGATE_AND_GROUP_BY || plan->children.size() != 1)
    {
        return;
    }
    auto& aggregate = plan->Cast<LogicalAggregate>();
    if (!aggregate.groups.empty() || !aggregate.grouping_functions.empty() ||
        aggregate.grouping_sets.size() > 1 ||
        (!aggregate.grouping_sets.empty() && !aggregate.grouping_sets[0].empty()) ||
        aggregate.expressions.size() != 1 || !IsCountStar(*aggregate.expressions[0]))
    {
        return;
    }
    auto& child = *aggregate.children[0];
    if (child.type != LogicalOperatorType::LOGICAL_GET || !child.children.empty())
    {
        return;
    }
    const auto& scan = child.Cast<LogicalGet>();
    if (scan.function.GetName() != "read_root_dataset" || !scan.bind_data ||
        scan.table_filters.HasFilters() || scan.table_filters.HasMultiColumnFilters() ||
        scan.dynamic_filters || scan.has_pushed_projection || scan.extra_info.sample_options ||
        !scan.scan_partition_indices.empty() || scan.row_group_order_options ||
        scan.source_ordinality != OrdinalityType::WITHOUT_ORDINALITY || !scan.expressions.empty())
    {
        return;
    }
    const auto& bind = scan.bind_data->Cast<DatasetBindData>();
    if (DatasetTaskPlanner::SupportsMetadataCount(bind))
    {
        plan = make_uniq<LogicalRootMetadataCount>(aggregate, bind);
    }
}
}

void RegisterRootMetadataCountOptimizer(ExtensionLoader& loader)
{
    auto& config = DBConfig::GetConfig(loader.GetDatabaseInstance());
    OptimizerExtension extension;
    extension.optimize_function = [](OptimizerExtensionInput&, unique_ptr<LogicalOperator>& plan)
    {
        OptimizeCount(plan);
        plan->ResolveOperatorTypes();
    };
    OptimizerExtension::Register(config, std::move(extension));
}
}
