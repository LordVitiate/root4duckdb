#include "root4duckdb/graph/graph_selection_optimizer.hpp"
#include "root4duckdb/graph/graph_selection_key.hpp"
#include "root4duckdb/graph/graph_key_collector.hpp"
#include "root4duckdb/graph/graph_selection_scan.hpp"
#include "root4duckdb/graph/graph_root_selection.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/extension/extension_loader.hpp"
#include "duckdb/optimizer/optimizer_extension.hpp"
#include "duckdb/planner/operator/logical_comparison_join.hpp"
#include "duckdb/planner/operator/logical_extension_operator.hpp"
#include "duckdb/planner/operator/logical_get.hpp"
#include "duckdb/planner/operator/logical_projection.hpp"
#include "duckdb/planner/expression/bound_columnref_expression.hpp"
#include "duckdb/planner/expression/bound_cast_expression.hpp"
#include "duckdb/planner/expression/bound_constant_expression.hpp"
#include "duckdb/function/scalar/compressed_materialization_utils.hpp"
#include "duckdb/planner/filter/expression_filter.hpp"
#include "duckdb/execution/physical_plan_generator.hpp"

#include <algorithm>
#include <unordered_set>

namespace duckdb::rootlake::graph
{
namespace
{
void OptimizeSelection(unique_ptr<LogicalOperator>& plan);
}

void RegisterGraphSelectionOptimizer(ExtensionLoader& loader)
{
    auto& config = DBConfig::GetConfig(loader.GetDatabaseInstance());
    config.AddExtensionOption("root_graph_selection", "Enable experimental graph composite selection",
                              LogicalType::BOOLEAN, Value::BOOLEAN(false));
    config.AddExtensionOption("root_graph_selection_budget_bytes", "Approximate memory budget for distinct graph keys",
                              LogicalType::UBIGINT, Value::UBIGINT(64ULL * 1024 * 1024));
    OptimizerExtension extension;
    extension.optimize_function = [](OptimizerExtensionInput& input, unique_ptr<LogicalOperator>& plan)
    {
        Value enabled;
        if (input.context.TryGetCurrentSetting(Identifier("root_graph_selection"), enabled) && enabled.GetValue<bool>())
        {
            OptimizeSelection(plan);
            plan->ResolveOperatorTypes();
        }
    };
    OptimizerExtension::Register(config, std::move(extension));
}

namespace
{
bool SupportedType(const LogicalType& type)
{
    switch (type.id())
    {
    case LogicalTypeId::TINYINT:
    case LogicalTypeId::SMALLINT:
    case LogicalTypeId::INTEGER:
    case LogicalTypeId::BIGINT:
    case LogicalTypeId::UTINYINT:
    case LogicalTypeId::USMALLINT:
    case LogicalTypeId::UINTEGER:
    case LogicalTypeId::UBIGINT:
        return true;
    case LogicalTypeId::VARCHAR:
        return StringType::GetCollation(type).empty();
    default:
        return false;
    }
}

bool SafeExpressions(const LogicalOperator& op)
{
    return std::all_of(op.expressions.begin(), op.expressions.end(), [](const unique_ptr<Expression>& expr)
    {
        return !expr->CanThrow() && !expr->IsVolatile();
    });
}

bool SafeScanFilters(const LogicalGet& scan)
{
    const auto safe = [](const TableFilter& filter)
    {
        if (filter.filter_type != TableFilterType::EXPRESSION_FILTER)
        {
            return false;
        }
        const auto& expression = filter.Cast<ExpressionFilter>().expr;
        return expression && !expression->CanThrow() && !expression->IsVolatile();
    };
    for (const auto& entry : scan.table_filters)
    {
        if (!safe(entry.Filter()))
        {
            return false;
        }
    }
    for (const auto& filter : scan.table_filters.GetMultiColumnFilters())
    {
        if (!safe(*filter))
        {
            return false;
        }
    }
    return true;
}

using GuardedExpressions = std::unordered_set<const Expression*>;

LogicalGet* ResolveProbe(LogicalOperator& op, ColumnBinding binding, GraphSelectionKey& key,
                         GuardedExpressions& guarded);

LogicalGet* ResolveProbeExpression(LogicalOperator& op, const Expression& expression, GraphSelectionKey& key,
                                   GuardedExpressions& guarded)
{
    if (expression.GetExpressionClass() == ExpressionClass::BOUND_COLUMN_REF)
    {
        return ResolveProbe(op, expression.Cast<BoundColumnRefExpression>().Binding(), key, guarded);
    }
    if (expression.IsVolatile() || expression.GetExpressionClass() != ExpressionClass::BOUND_FUNCTION ||
        key.storage_type != key.type)
    {
        return nullptr;
    }
    const auto& function = expression.Cast<BoundFunctionExpression>();
    const auto cm = CMUtils::GetExpressionType(function);
    if (cm == CMExpressionType::COMPRESS)
    {
        const auto& args = function.GetChildren();
        if (args.size() != 2 || args[0]->GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF ||
            args[1]->GetExpressionClass() != ExpressionClass::BOUND_CONSTANT ||
            !SupportedType(args[0]->GetReturnType()) || !args[0]->GetReturnType().IsIntegral() ||
            !key.type.IsUnsigned() || expression.GetReturnType() != key.type)
        {
            return nullptr;
        }
        const auto& offset = args[1]->Cast<BoundConstantExpression>().GetValue();
        const auto& source = args[0]->GetReturnType();
        if (offset.IsNull() || offset.type() != source)
        {
            return nullptr;
        }
        const auto min = HugeIntValue::Get(offset.DefaultCastAs(LogicalType::HUGEINT));
        const auto width = HugeIntValue::Get(Value::MaximumValue(key.type).DefaultCastAs(LogicalType::HUGEINT));
        const auto maximum = HugeIntValue::Get(Value::MaximumValue(source).DefaultCastAs(LogicalType::HUGEINT));
        key.storage_type = source;
        key.compression_offset = offset;
        key.compression_upper = Value::HUGEINT(std::min(min + width, maximum)).DefaultCastAs(source);
        key.preserve_cast_errors = true;
        guarded.insert(&expression);
        return ResolveProbe(op, args[0]->Cast<BoundColumnRefExpression>().Binding(), key, guarded);
    }
    if (!BoundCastExpression::IsCast(expression) || !BoundCastExpression::HasValidBindData(function) ||
        !BoundCastExpression::IsDefaultCast(function))
    {
        return nullptr;
    }
    const auto& child = BoundCastExpression::Child(function);
    const auto& source = child.GetReturnType();
    if (!SupportedType(source) || !source.IsIntegral() || !key.type.IsIntegral() ||
        expression.GetReturnType() != key.type || child.GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF ||
        (expression.CanThrow() && cm != CMExpressionType::CAST))
    {
        return nullptr;
    }
    key.storage_type = source;
    key.preserve_cast_errors = expression.CanThrow();
    if (key.preserve_cast_errors)
    {
        guarded.insert(&expression);
    }
    return ResolveProbe(op, child.Cast<BoundColumnRefExpression>().Binding(), key, guarded);
}

bool SafeProbePath(const LogicalOperator& op, const GuardedExpressions& guarded)
{
    if (op.type == LogicalOperatorType::LOGICAL_GET)
    {
        return true;
    }
    if (op.children.size() != 1)
    {
        return false;
    }
    for (const auto& expression : op.expressions)
    {
        if (expression->IsVolatile() || (expression->CanThrow() && !guarded.count(expression.get())))
        {
            return false;
        }
    }
    return SafeProbePath(*op.children[0], guarded);
}

LogicalGet* ResolveProbe(LogicalOperator& op, ColumnBinding binding, GraphSelectionKey& key,
                         GuardedExpressions& guarded)
{
    if (op.type == LogicalOperatorType::LOGICAL_PROJECTION && op.children.size() == 1)
    {
        auto& projection = op.Cast<LogicalProjection>();
        if (binding.table_index != projection.table_index || !binding.column_index.IsValid() ||
            binding.column_index.GetIndex() >= projection.expressions.size())
        {
            return nullptr;
        }
        const auto& expression = *projection.expressions[binding.column_index.GetIndex()];
        return ResolveProbeExpression(*op.children[0], expression, key, guarded);
    }
    if (op.type == LogicalOperatorType::LOGICAL_FILTER && op.children.size() == 1 && SafeExpressions(op))
    {
        return ResolveProbe(*op.children[0], binding, key, guarded);
    }
    if (op.type != LogicalOperatorType::LOGICAL_GET || !op.children.empty())
    {
        return nullptr;
    }
    auto& scan = op.Cast<LogicalGet>();
    const auto name = scan.function.GetName();
    if ((name != "seq_scan" && name != "read_root_dataset") || !scan.bind_data ||
        !scan.function.filter_pushdown || !scan.function.init_global ||
        scan.function.global_initialization != TableFunctionInitialization::INITIALIZE_ON_EXECUTE ||
        scan.has_pushed_projection || scan.extra_info.sample_options || !scan.scan_partition_indices.empty() ||
        scan.row_group_order_options || scan.source_ordinality != OrdinalityType::WITHOUT_ORDINALITY ||
        binding.table_index != scan.table_index || !binding.column_index.IsValid() ||
        binding.column_index.GetIndex() >= scan.GetColumnIds().size())
    {
        return nullptr;
    }
    if (!SafeScanFilters(scan) || (name == "read_root_dataset" && !SupportsRootSelection(*scan.bind_data)))
    {
        return nullptr;
    }
    const auto& column = scan.GetColumnIds()[binding.column_index];
    if (column.IsVirtualColumn() || !column.HasPrimaryIndex() || scan.GetColumnType(column) != key.storage_type)
    {
        return nullptr;
    }
    key.probe_position = binding.column_index.GetIndex();
    key.source_column = column.GetPrimaryIndex();
    return &scan;
}

bool Analyze(LogicalComparisonJoin& join, vector<GraphSelectionKey>& keys)
{
    if ((join.join_type != JoinType::INNER && join.join_type != JoinType::SEMI) || join.children.size() != 2 ||
        join.conditions.size() < 2)
    {
        return false;
    }
    const auto build_bindings = join.children[1]->GetColumnBindings();
    LogicalGet* target = nullptr;
    GuardedExpressions guarded;
    for (const auto& condition : join.conditions)
    {
        const auto& left = condition.GetLHS();
        const auto& right = condition.GetRHS();
        if (left.IsVolatile() || right.IsVolatile() || left.CanThrow() || right.CanThrow())
        {
            return false;
        }
        const bool null_equal = condition.GetComparisonType() == ExpressionType::COMPARE_NOT_DISTINCT_FROM;
        if ((!null_equal && condition.GetComparisonType() != ExpressionType::COMPARE_EQUAL) ||
            right.GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF ||
            left.GetReturnType() != right.GetReturnType() || !SupportedType(left.GetReturnType()) ||
            keys.size() == 8)
        {
            continue;
        }
        const auto build = right.Cast<BoundColumnRefExpression>().Binding();
        const auto position = std::find(build_bindings.begin(), build_bindings.end(), build);
        if (position == build_bindings.end())
        {
            return false;
        }
        GraphSelectionKey key{static_cast<idx_t>(position - build_bindings.begin()), 0, 0,
                              left.GetReturnType(), left.GetReturnType()};
        key.null_equal = null_equal;
        auto* scan = ResolveProbeExpression(*join.children[0], left, key, guarded);
        if (!scan || (target && target != scan) ||
            std::any_of(keys.begin(), keys.end(), [&](const GraphSelectionKey& old)
            { return old.probe_position == key.probe_position; }))
        {
            return false;
        }
        target = scan;
        keys.push_back(std::move(key));
    }
    return target != nullptr && keys.size() >= 2 && SafeProbePath(*join.children[0], guarded);
}

reference<PhysicalOperator>* FindProbe(reference<PhysicalOperator>& slot)
{
    auto& op = slot.get();
    if (op.type == PhysicalOperatorType::TABLE_SCAN)
    {
        return &slot;
    }
    if ((op.type != PhysicalOperatorType::FILTER && op.type != PhysicalOperatorType::PROJECTION) ||
        op.children.size() != 1)
    {
        return nullptr;
    }
    return FindProbe(op.children[0]);
}

bool PhysicalKeysMatch(const PhysicalTableScan& scan, const PhysicalOperator& build,
                       const vector<GraphSelectionKey>& keys)
{
    if (!scan.function.init_global ||
        scan.function.global_initialization != TableFunctionInitialization::INITIALIZE_ON_EXECUTE ||
        (scan.function.GetName() != "seq_scan" && scan.function.GetName() != "read_root_dataset"))
    {
        return false;
    }
    for (const auto& key : keys)
    {
        if (key.build_index >= build.types.size() || build.types[key.build_index] != key.type ||
            key.probe_position >= scan.column_ids.size() || key.source_column >= scan.returned_types.size() ||
            scan.column_ids[key.probe_position].IsVirtualColumn() ||
            !scan.column_ids[key.probe_position].HasPrimaryIndex() ||
            scan.column_ids[key.probe_position].GetPrimaryIndex() != key.source_column ||
            scan.returned_types[key.source_column] != key.storage_type)
        {
            return false;
        }
    }
    return true;
}

class LogicalGraphSelection final : public LogicalExtensionOperator
{
  public:
    LogicalGraphSelection(unique_ptr<LogicalOperator> child, vector<GraphSelectionKey> keys_p)
        : keys(std::move(keys_p))
    {
        SetEstimatedCardinality(child->estimated_cardinality);
        children.push_back(std::move(child));
    }
    vector<ColumnBinding> GetColumnBindings() override { return children[0]->GetColumnBindings(); }
    string GetName() const override { return "GRAPH_SELECTION"; }
    bool SupportSerialization() const override { return false; }
    optional_ptr<const string> GetTypeBindingVerificationIdentifier() const noexcept override { return &identity; }

    PhysicalOperator& CreatePlan(ClientContext&, PhysicalPlanGenerator& planner) override
    {
        auto& join = planner.CreatePlan(*children[0]);
        if (join.type != PhysicalOperatorType::HASH_JOIN || join.children.size() != 2)
        {
            return join;
        }
        auto* probe = FindProbe(join.children[0]);
        if (!probe)
        {
            return join;
        }
        auto& scan = probe->get().Cast<PhysicalTableScan>();
        auto& build = join.children[1].get();
        if (!PhysicalKeysMatch(scan, build, keys))
        {
            return join;
        }
        auto& collector = planner.Make<GraphKeyCollector>(build, keys).Cast<GraphKeyCollector>();
        auto& selected_scan = planner.Make<GraphSelectionScan>(scan, collector, keys);
        join.children[1] = reference<PhysicalOperator>(collector);
        *probe = reference<PhysicalOperator>(selected_scan);
        return join;
    }
  protected:
    void ResolveTypes() override { types = children[0]->types; }

  private:
    vector<GraphSelectionKey> keys;
    const string identity = "GRAPH_SELECTION";
};

void OptimizeSelection(unique_ptr<LogicalOperator>& plan)
{
    if (plan->type == LogicalOperatorType::LOGICAL_RECURSIVE_CTE)
    {
        return;
    }
    for (auto& child : plan->children)
    {
        OptimizeSelection(child);
    }
    if (plan->type != LogicalOperatorType::LOGICAL_COMPARISON_JOIN)
    {
        return;
    }
    vector<GraphSelectionKey> keys;
    if (Analyze(plan->Cast<LogicalComparisonJoin>(), keys))
    {
        plan = make_uniq<LogicalGraphSelection>(std::move(plan), std::move(keys));
    }
}
}
}
