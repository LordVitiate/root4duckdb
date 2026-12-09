#include "root4duckdb/aggregate/root_aggregate_optimizer.hpp"
#include "root4duckdb/aggregate/root_aggregate_logical.hpp"
#include "root4duckdb/aggregate/root_aggregate_buffer.hpp"
#include "root4duckdb/core/root_runtime_settings.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_structural_lineage.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/planner/expression/bound_columnref_expression.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace duckdb::rootlake
{
namespace
{

bool EligibleSource(const DatasetBindData& bind)
{
    return bind.event_group_ownership && bind.row_limit == std::numeric_limits<uint64_t>::max();
}

bool FixedStateType(const LogicalType& type)
{
    if (type.id() == LogicalTypeId::STRUCT)
    {
        for (const auto& child : StructType::GetChildTypes(type))
        {
            if (!FixedStateType(child.second))
            {
                return false;
            }
        }
        return true;
    }
    return type.id() == LogicalTypeId::BOOLEAN ||
           (type.IsNumeric() && type.InternalType() != PhysicalType::VARCHAR);
}

bool FixedStateField(const LogicalType& type, const AggregateStateField& field)
{
    if (field.GetAlignment() > alignof(std::max_align_t))
    {
        return false;
    }
    switch (field.kind)
    {
    case AggregateFieldKind::PRIMITIVE:
        return FixedStateType(type) && type.id() != LogicalTypeId::STRUCT && field.children.empty() &&
               field.field_size == GetTypeIdSize(type.InternalType());
    case AggregateFieldKind::OPTIONAL_VALUE:
        return field.children.size() == 1 && FixedStateField(type, field.children.front());
    case AggregateFieldKind::STRUCT:
    {
        if (type.id() != LogicalTypeId::STRUCT)
        {
            return false;
        }
        const auto& children = StructType::GetChildTypes(type);
        if (children.size() != field.children.size())
        {
            return false;
        }
        for (idx_t i = 0; i < children.size(); ++i)
        {
            if (!FixedStateField(children[i].second, field.children[i]))
            {
                return false;
            }
        }
        return true;
    }
    default:
        return false;
    }
}

bool EligibleAggregate(const BoundAggregateExpression& aggregate)
{
    const auto& function = aggregate.Function();
    const auto& definition = function.GetDefinition();
    if (!definition || definition->GetCatalogName() != Identifier::SystemCatalog() ||
        aggregate.IsDistinct() || aggregate.GetOrderBys() ||
        aggregate.StateExportMode() != AggregateStateExportMode::NONE ||
        !function.HasStateInitCallback() || !function.HasStateSizeCallback() ||
        !function.HasStateUpdateCallback() || !function.HasStateFinalizeCallback() ||
        !function.HasGetStateTypeCallback() || function.HasStateDestructorCallback() ||
        function.HasInitLocalStateFinalizeCallback() || function.IsHolistic() ||
        !FixedStateType(aggregate.GetReturnType()))
    {
        return false;
    }
    try
    {
        const auto layout = function.GetStateType(aggregate.BindInfo().get());
        return layout.total_state_size != 0 &&
               layout.total_state_size <= RootAggregateBuffer::StateStride(aggregate) &&
               FixedStateField(layout.type, layout.field);
    }
    catch (const NotImplementedException&)
    {
        return false;
    }
}

bool ResolveGroupPrefix(LogicalAggregate& aggregate, RootStructuralColumn& domain)
{
    vector<bool> levels(aggregate.groups.size(), false);
    for (const auto& group : aggregate.groups)
    {
        if (group->GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF)
        {
            return false;
        }
        RootStructuralColumn column;
        if (!ResolveRootStructuralColumn(*aggregate.children[0],
                group->Cast<BoundColumnRefExpression>().Binding(), column) ||
            !column.left || column.level >= levels.size() || levels[column.level] ||
            group->GetReturnType() != (column.level == 0 ? LogicalType::UBIGINT : LogicalType::INTEGER))
        {
            return false;
        }
        if (domain.left && (domain.left != column.left || domain.right != column.right))
        {
            return false;
        }
        domain = column;
        levels[column.level] = true;
    }
    return domain.left && EligibleSource(*domain.left) &&
           (!domain.right || EligibleSource(*domain.right));
}

idx_t GroupUpperBound(const RootStructuralColumn& domain, idx_t key_count)
{
    const auto bound = [&](const DatasetBindData& source)
    {
        return key_count == 1 ? source.event_group_upper_bound : source.estimated_cardinality;
    };
    return domain.right ? std::min(bound(*domain.left), bound(*domain.right)) : bound(*domain.left);
}

idx_t SaturatingMultiply(idx_t a, idx_t b)
{
    return b && a > std::numeric_limits<idx_t>::max() / b ? std::numeric_limits<idx_t>::max() : a * b;
}

void OptimizeAggregate(ClientContext& context, unique_ptr<LogicalOperator>& plan, bool force)
{
    for (auto& child : plan->children)
    {
        OptimizeAggregate(context, child, force);
    }
    if (plan->type != LogicalOperatorType::LOGICAL_AGGREGATE_AND_GROUP_BY)
    {
        return;
    }
    auto& aggregate = plan->Cast<LogicalAggregate>();
    if (aggregate.children.size() != 1 || aggregate.groups.empty() ||
        aggregate.expressions.empty() || !aggregate.grouping_functions.empty() ||
        aggregate.grouping_sets.size() > 1 ||
        (!aggregate.grouping_sets.empty() && aggregate.grouping_sets[0].size() != aggregate.groups.size()))
    {
        return;
    }
    RootStructuralColumn domain;
    if (!ResolveGroupPrefix(aggregate, domain))
    {
        return;
    }
    idx_t state_bytes = 64;
    for (idx_t i = 1; i < aggregate.groups.size(); ++i)
    {
        if (sizeof(int32_t) > std::numeric_limits<idx_t>::max() - state_bytes)
        {
            return;
        }
        state_bytes += sizeof(int32_t);
    }
    for (const auto& expression : aggregate.expressions)
    {
        if (expression->GetExpressionClass() != ExpressionClass::BOUND_AGGREGATE ||
            !EligibleAggregate(expression->Cast<BoundAggregateExpression>()))
        {
            return;
        }
        const auto stride = RootAggregateBuffer::StateStride(expression->Cast<BoundAggregateExpression>());
        if (stride > std::numeric_limits<idx_t>::max() - state_bytes)
        {
            return;
        }
        state_bytes += stride;
    }
    const auto groups = GroupUpperBound(domain, aggregate.groups.size());
    const auto runtime = RootRuntimeSettings::From(context);
    // Reserve most of the engine budget for readers, other operators and output.
    const auto hash_budget = runtime.available_memory_bytes / 4;
    const auto hash_bytes = SaturatingMultiply(groups, state_bytes);
    const auto batch_groups = SaturatingMultiply(runtime.threads, STANDARD_VECTOR_SIZE);
    if (!force && hash_bytes <= hash_budget && groups <= batch_groups)
    {
        return;
    }
    domain.left->require_disjoint_entries = true;
    if (domain.right)
    {
        domain.right->require_disjoint_entries = true;
    }
    plan = make_uniq<LogicalRootAggregate>(aggregate, groups, hash_bytes, hash_budget);
}

} // namespace

void OptimizeRootAggregates(ClientContext& context, unique_ptr<LogicalOperator>& plan)
{
    Value value;
    const auto mode = context.TryGetCurrentSetting(Identifier("root_structural_aggregate"), value) ?
                      value.GetValue<string>() : string("auto");
    if (mode == "off")
    {
        return;
    }
    if (mode != "auto" && mode != "on")
    {
        throw InvalidInputException("root_structural_aggregate must be auto, on or off");
    }
    OptimizeAggregate(context, plan, mode == "on");
}

} // namespace duckdb::rootlake
