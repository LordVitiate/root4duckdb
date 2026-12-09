#include "root4duckdb/join/root_join.hpp"
#include "root4duckdb/aggregate/root_aggregate_optimizer.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_structural_lineage.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include "duckdb/execution/operator/scan/physical_table_scan.hpp"
#include "duckdb/execution/physical_plan_generator.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/extension/extension_loader.hpp"
#include "duckdb/optimizer/optimizer_extension.hpp"
#include "duckdb/optimizer/column_binding_replacer.hpp"
#include "duckdb/optimizer/optimizer.hpp"
#include "duckdb/planner/binder.hpp"
#include "duckdb/planner/operator/logical_projection.hpp"
#include "duckdb/planner/expression/bound_columnref_expression.hpp"
#include "duckdb/planner/operator/logical_comparison_join.hpp"
#include "duckdb/planner/operator/logical_extension_operator.hpp"
#include "duckdb/planner/operator/logical_get.hpp"

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

namespace duckdb::rootlake
{
namespace
{
void OptimizeJoin(OptimizerExtensionInput& input, unique_ptr<LogicalOperator>& plan, LogicalOperator& root);

} // namespace

void RegisterRootJoinOptimizer(ExtensionLoader& loader)
{
    OptimizerExtension optimizer_extension;
    optimizer_extension.optimize_function = [](OptimizerExtensionInput& input, unique_ptr<LogicalOperator>& plan)
    {
        OptimizeJoin(input, plan, *plan);
        plan->ResolveOperatorTypes();
        OptimizeRootAggregates(input.context, plan);
        plan->ResolveOperatorTypes();
    };
    OptimizerExtension::Register(DBConfig::GetConfig(loader.GetDatabaseInstance()), std::move(optimizer_extension));
}

namespace
{


bool SameDataset(const DatasetBindData& left, const DatasetBindData& right)
{
    const auto& a = left.sources;
    const auto& b = right.sources;
    if (left.catalog_path != right.catalog_path || left.dictionary != right.dictionary ||
        left.root_access.dictionary_cleanup_mode != right.root_access.dictionary_cleanup_mode ||
        a.snapshot_id != b.snapshot_id || a.files != b.files || a.baskets != b.baskets ||
        a.schemas != b.schemas || a.access != b.access || a.sql_tables != b.sql_tables ||
        a.path_sources != b.path_sources || left.path_predicates.size() || right.path_predicates.size() ||
        left.entry_selection_active || right.entry_selection_active ||
        left.entry_pruning.known || right.entry_pruning.known ||
        left.event_pruning.known || right.event_pruning.known ||
        left.row_limit != std::numeric_limits<uint64_t>::max() ||
        right.row_limit != std::numeric_limits<uint64_t>::max())
    {
        return false;
    }
    const auto left_path = ParsePathPrefix(left.logical_path);
    const auto right_path = ParsePathPrefix(right.logical_path);
    if (left_path.root_class.empty() || left_path.root_class != right_path.root_class)
    {
        return false;
    }
    const idx_t depth = std::min(left.index_names.size(), right.index_names.size());
    for (idx_t i = 0; i < depth; ++i)
    {
        if (left.index_names[i] != right.index_names[i])
        {
            return false;
        }
    }
    return true;
}

bool EligibleScan(const LogicalOperator& op)
{
    if (op.type != LogicalOperatorType::LOGICAL_GET || !op.children.empty())
    {
        return false;
    }
    const auto& scan = op.Cast<LogicalGet>();
    if (scan.function.GetName() != "read_root_dataset" || !scan.bind_data ||
        scan.table_filters.HasFilters() || scan.table_filters.HasMultiColumnFilters() ||
        scan.GetColumnIds().empty() || scan.has_pushed_projection || scan.extra_info.sample_options ||
        !scan.scan_partition_indices.empty() || scan.row_group_order_options ||
        scan.source_ordinality != OrdinalityType::WITHOUT_ORDINALITY)
    {
        return false;
    }
    return true;
}

bool ScanColumn(const LogicalGet& scan, const ColumnBinding& binding, column_t& column)
{
    if (binding.table_index != scan.table_index || !binding.column_index.IsValid() ||
        binding.column_index.GetIndex() >= scan.GetColumnIds().size())
    {
        return false;
    }
    const auto& index = scan.GetColumnIds()[binding.column_index];
    if (index.IsVirtualColumn() || !index.HasPrimaryIndex())
    {
        return false;
    }
    column = index.GetPrimaryIndex();
    return true;
}

bool JoinKeysMatch(const LogicalComparisonJoin& join, const LogicalGet& left, const LogicalGet& right, idx_t depth)
{
    if (join.conditions.size() != depth + 1)
    {
        return false;
    }
    std::vector<bool> found(depth + 1, false);
    for (const auto& condition : join.conditions)
    {
        if (condition.GetComparisonType() != ExpressionType::COMPARE_EQUAL ||
            condition.GetLHS().GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF ||
            condition.GetRHS().GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF)
        {
            return false;
        }
        auto l = condition.GetLHS().Cast<BoundColumnRefExpression>().Binding();
        auto r = condition.GetRHS().Cast<BoundColumnRefExpression>().Binding();
        if (l.table_index == right.table_index)
        {
            std::swap(l, r);
        }
        column_t lcol = 0;
        column_t rcol = 0;
        if (!ScanColumn(left, l, lcol) || !ScanColumn(right, r, rcol) || lcol > depth || lcol != rcol ||
            found[lcol])
        {
            return false;
        }
        found[lcol] = true;
    }
    return std::all_of(found.begin(), found.end(), [](bool present) { return present; });
}

bool AddScanColumns(const LogicalGet& scan, const DatasetBindData& bind, bool left,
                    const vector<ProjectionIndex>& projection_map, RootJoinBindData& result)
{
    auto append = [&](ProjectionIndex position)
    {
        if (position.GetIndex() >= scan.GetColumnIds().size())
        {
            return false;
        }
        const auto& index = scan.GetColumnIds()[position];
        if (index.IsVirtualColumn() || !index.HasPrimaryIndex())
        {
            return false;
        }
        const column_t column = index.GetPrimaryIndex();
        if (static_cast<idx_t>(column) > bind.entry_id_column)
        {
            return false;
        }
        result.columns.push_back({left, column, scan.GetColumnType(index)});
        return true;
    };
    auto append_output = [&](ProjectionIndex position)
    {
        if (!position.IsValid())
        {
            return false;
        }
        if (scan.projection_ids.empty())
        {
            return append(position);
        }
        if (position.GetIndex() >= scan.projection_ids.size())
        {
            return false;
        }
        return append(scan.projection_ids[position.GetIndex()]);
    };
    const idx_t available = scan.projection_ids.empty() ? scan.GetColumnIds().size() :
                           scan.projection_ids.size();
    if (projection_map.empty())
    {
        for (auto position : ProjectionIndex::GetIndexes(available))
        {
            if (!append_output(position))
            {
                return false;
            }
        }
    }
    else
    {
        for (const auto position : projection_map)
        {
            if (position.GetIndex() >= available || !append_output(position))
            {
                return false;
            }
        }
    }
    return true;
}

unique_ptr<RootJoinBindData> TryBindJoin(const LogicalComparisonJoin& join)
{
    if (join.join_type != JoinType::INNER || join.children.size() != 2 || !EligibleScan(*join.children[0]) ||
        !EligibleScan(*join.children[1]))
    {
        return nullptr;
    }
    const auto& left = join.children[0]->Cast<LogicalGet>();
    const auto& right = join.children[1]->Cast<LogicalGet>();
    const auto& lbind = left.bind_data->Cast<DatasetBindData>();
    const auto& rbind = right.bind_data->Cast<DatasetBindData>();
    if (!SameDataset(lbind, rbind))
    {
        return nullptr;
    }
    const idx_t depth = std::min(lbind.index_names.size(), rbind.index_names.size());
    if (!JoinKeysMatch(join, left, right, depth))
    {
        return nullptr;
    }
    auto bind = make_uniq<RootJoinBindData>();
    bind->left = lbind.Copy();
    bind->right = rbind.Copy();
    bind->key_depth = depth;
    if (!AddScanColumns(left, lbind, true, join.left_projection_map, *bind) ||
        !AddScanColumns(right, rbind, false, join.right_projection_map, *bind))
    {
        return nullptr;
    }
    return bind;
}

class LogicalRootJoin final : public LogicalExtensionOperator
{
  public:
    explicit LogicalRootJoin(unique_ptr<RootJoinBindData> bind_p, vector<ColumnBinding> bindings_p,
                             vector<LogicalType> types_p, idx_t cardinality)
        : bind(std::move(bind_p)), bindings(std::move(bindings_p)), output_types(std::move(types_p))
    {
        SetEstimatedCardinality(cardinality);
    }

    vector<ColumnBinding> GetColumnBindings() override { return bindings; }
    string GetName() const override { return "ROOT_STRUCTURAL_JOIN"; }
    bool SupportSerialization() const override { return false; }
    optional_ptr<const string> GetTypeBindingVerificationIdentifier() const noexcept override { return &identity; }

    bool StructuralColumn(const ColumnBinding& binding, RootStructuralColumn& result) const
    {
        for (idx_t i = 0; i < bindings.size(); ++i)
        {
            if (bindings[i] == binding && bind->columns[i].column <= bind->key_depth)
            {
                result.left = &bind->left->Cast<DatasetBindData>();
                result.right = &bind->right->Cast<DatasetBindData>();
                result.level = bind->columns[i].column;
                return true;
            }
        }
        return false;
    }

    PhysicalOperator& CreatePlan(ClientContext&, PhysicalPlanGenerator& planner) override
    {
        TableFunction root_structural_join(
            "ROOT_STRUCTURAL_JOIN",
            {},
            RootJoinScan,
            nullptr,
            RootJoinInit,
            RootJoinInitLocal);
        root_structural_join.order_preservation_type = OrderPreservationType::NO_ORDER;
        root_structural_join.verify_serialization = false;
        root_structural_join.get_metrics = RootJoinMetrics;
        BoundTableFunction bound(root_structural_join);
        vector<ColumnIndex> columns;
        vector<string> names;
        for (idx_t i = 0; i < output_types.size(); ++i)
        {
            columns.emplace_back(i);
            names.push_back("root_join_" + std::to_string(i));
        }
        return planner.Make<PhysicalTableScan>(output_types, std::move(bound), std::move(bind),
                                               output_types, std::move(columns), vector<idx_t>{},
                                               std::move(names), nullptr, estimated_cardinality,
                                               ExtraOperatorInfo{}, vector<Value>{}, virtual_column_map_t{});
    }

  protected:
    void ResolveTypes() override { types = output_types; }

  private:
    unique_ptr<RootJoinBindData> bind;
    vector<ColumnBinding> bindings;
    vector<LogicalType> output_types;
    const string identity = "ROOT_STRUCTURAL_JOIN";
};

bool RootRelationSource(const LogicalOperator& op)
{
    if (op.type == LogicalOperatorType::LOGICAL_GET)
    {
        const auto& name = op.Cast<LogicalGet>().function.GetName();
        return name == "read_root" || name == "read_root_dataset";
    }
    if (op.type == LogicalOperatorType::LOGICAL_EXTENSION_OPERATOR && op.GetName() == "ROOT_STRUCTURAL_JOIN")
    {
        return true;
    }
    for (const auto& child : op.children)
    {
        if (RootRelationSource(*child))
        {
            return true;
        }
    }
    return false;
}

bool NeedsProjectionBarrier(const LogicalComparisonJoin& join)
{
    if (join.children.size() != 2 || join.conditions.empty() ||
        (!RootRelationSource(*join.children[0]) && !RootRelationSource(*join.children[1])))
    {
        return false;
    }
    const bool existence_join = join.join_type == JoinType::SEMI || join.join_type == JoinType::ANTI ||
                                join.join_type == JoinType::RIGHT_SEMI || join.join_type == JoinType::RIGHT_ANTI;
    if (join.join_type != JoinType::INNER && !existence_join)
    {
        return false;
    }
    if (!std::all_of(join.conditions.begin(), join.conditions.end(), [](const JoinCondition& condition)
        {
            return condition.GetComparisonType() == ExpressionType::COMPARE_EQUAL;
        }))
    {
        return false;
    }
    return existence_join || join.conditions.size() > 1 || !join.left_projection_map.empty() ||
           !join.right_projection_map.empty() ||
           std::any_of(join.conditions.begin(), join.conditions.end(), [](const JoinCondition& condition)
           {
               return condition.GetLHS().GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF ||
                      condition.GetRHS().GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF;
           });
}

void WrapJoinChild(OptimizerExtensionInput& input, unique_ptr<LogicalOperator>& join, LogicalOperator& root,
                   idx_t child_index)
{
    auto& child = join->children[child_index];
    child->ResolveOperatorTypes();
    const auto old_bindings = child->GetColumnBindings();
    if (old_bindings.size() != child->types.size())
    {
        throw InternalException("ROOT join projection has inconsistent bindings and types");
    }
    if (old_bindings.empty())
    {
        return;
    }
    vector<unique_ptr<Expression>> expressions;
    expressions.reserve(old_bindings.size());
    for (idx_t i = old_bindings.size(); i-- > 0;)
    {
        expressions.push_back(make_uniq<BoundColumnRefExpression>(child->types[i], old_bindings[i]));
    }
    const auto table_index = input.optimizer.binder.GenerateTableIndex();
    vector<ColumnBinding> new_bindings;
    new_bindings.reserve(old_bindings.size());
    for (idx_t i = 0; i < old_bindings.size(); ++i)
    {
        new_bindings.emplace_back(table_index, ProjectionIndex(old_bindings.size() - 1 - i));
    }
    ColumnBindingRewrite::RewriteChild(join, child_index,
                                      [&](unique_ptr<LogicalOperator>& source, BindingReplacementGraph& replacements)
    {
        auto projection = make_uniq<LogicalProjection>(table_index, std::move(expressions));
        if (source->has_estimated_cardinality)
        {
            projection->SetEstimatedCardinality(source->estimated_cardinality);
        }
        projection->children.push_back(std::move(source));
        source = std::move(projection);
        for (idx_t i = 0; i < old_bindings.size(); ++i)
        {
            replacements.Add(old_bindings[i], new_bindings[i]);
        }
    });
    ColumnBindingReplacer replacer;
    replacer.AddReplacements(old_bindings, new_bindings);
    replacer.stop_operator = join->children[child_index].get();
    replacer.VisitOperator(root);
}

void OptimizeJoin(OptimizerExtensionInput& input, unique_ptr<LogicalOperator>& plan, LogicalOperator& root)
{
    for (auto& child : plan->children)
    {
        OptimizeJoin(input, child, root);
    }
    if (plan->type != LogicalOperatorType::LOGICAL_COMPARISON_JOIN)
    {
        return;
    }
    auto& join = plan->Cast<LogicalComparisonJoin>();
    auto bind = TryBindJoin(join);
    if (!bind)
    {
        if (NeedsProjectionBarrier(join))
        {
            WrapJoinChild(input, plan, root, 0);
            WrapJoinChild(input, plan, root, 1);
        }
        return;
    }
    join.ResolveOperatorTypes();
    auto bindings = join.GetColumnBindings();
    auto types = join.types;
    if (types.size() != bind->columns.size() || bindings.size() != types.size())
    {
        return;
    }
    for (idx_t i = 0; i < types.size(); ++i)
    {
        if (types[i] != bind->columns[i].type)
        {
            throw InternalException("ROOT structural join output type does not match its resolved binding");
        }
    }
    const idx_t estimate = join.has_estimated_cardinality ? join.estimated_cardinality :
                           std::max(join.children[0]->estimated_cardinality,
                                    join.children[1]->estimated_cardinality);
    plan = make_uniq<LogicalRootJoin>(std::move(bind), std::move(bindings), std::move(types), estimate);
}

} // namespace

bool RootJoinStructuralColumn(LogicalOperator& op, const ColumnBinding& binding, RootStructuralColumn& result)
{
    if (op.type != LogicalOperatorType::LOGICAL_EXTENSION_OPERATOR || op.GetName() != "ROOT_STRUCTURAL_JOIN")
    {
        return false;
    }
    return static_cast<LogicalRootJoin&>(op).StructuralColumn(binding, result);
}

} // namespace duckdb::rootlake
