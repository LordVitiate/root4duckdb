#include "root4duckdb/graph/graph_selection_scan.hpp"
#include "root4duckdb/graph/graph_key_collector.hpp"
#include "root4duckdb/graph/graph_root_selection.hpp"
#include "duckdb/planner/filter/expression_filter.hpp"
#include "duckdb/planner/expression/bound_reference_expression.hpp"
#include "duckdb/planner/expression/bound_cast_expression.hpp"
#include "duckdb/planner/expression/bound_operator_expression.hpp"
#include <algorithm>
#include <optional>
#include "duckdb/common/exception.hpp"
#include <atomic>

namespace duckdb::rootlake::graph
{
namespace
{
struct ScanSelectionState final : GlobalOperatorState
{
    unique_ptr<TableFilterSet> filters;
    unique_ptr<FunctionData> runtime_bind;
    std::atomic<idx_t> key_count{DConstants::INVALID_INDEX};
    std::atomic<const char*> mode{nullptr};
};

constexpr idx_t MAX_FILTER_TERMS = 128;

unique_ptr<Expression> Compare(const GraphSelectionKey& key, idx_t position, ExpressionType type, const Value& value)
{
    return BoundComparisonExpression::Create(type, make_uniq<BoundReferenceExpression>(key.storage_type, position),
                                             make_uniq<BoundConstantExpression>(value));
}

unique_ptr<Expression> IsNull(unique_ptr<Expression> expression)
{
    auto result = make_uniq<BoundOperatorExpression>(ExpressionType::OPERATOR_IS_NULL, LogicalType::BOOLEAN);
    result->GetChildrenMutable().push_back(std::move(expression));
    return result;
}

bool KeyLess(const Value& left, const Value& right)
{
    if (left.IsNull() || right.IsNull())
    {
        return left.IsNull() && !right.IsNull();
    }
    return left < right;
}

unique_ptr<Expression> AxisEnvelope(const GraphSelectionKey& key, idx_t position, const GraphKeyRows& rows,
                                    idx_t begin, idx_t end)
{
    std::optional<Value> lower, upper;
    bool has_null = false;
    for (idx_t row = begin; row < end; ++row)
    {
        const auto& value = rows[row][position];
        if (value.IsNull())
        {
            has_null = true;
            continue;
        }
        if (!lower || value < *lower)
        {
            lower = value;
        }
        if (!upper || value > *upper)
        {
            upper = value;
        }
    }
    vector<unique_ptr<Expression>> choices;
    if (lower && *lower == *upper)
    {
        choices.push_back(Compare(key, position, ExpressionType::COMPARE_EQUAL, *lower));
    }
    else if (lower)
    {
        vector<unique_ptr<Expression>> bounds;
        bounds.push_back(Compare(key, position, ExpressionType::COMPARE_GREATERTHANOREQUALTO, *lower));
        bounds.push_back(Compare(key, position, ExpressionType::COMPARE_LESSTHANOREQUALTO, *upper));
        choices.push_back(BoundConjunctionExpression::Create(ExpressionType::CONJUNCTION_AND, std::move(bounds)));
    }
    if (has_null)
    {
        choices.push_back(IsNull(make_uniq<BoundReferenceExpression>(key.storage_type, position)));
    }
    return BoundConjunctionExpression::Create(ExpressionType::CONJUNCTION_OR, std::move(choices));
}

unique_ptr<TableFilter> TupleFilter(const vector<GraphSelectionKey>& keys, GraphKeyRows& rows)
{
    vector<ProjectionIndex> positions;
    for (const auto& key : keys)
    {
        positions.emplace_back(key.probe_position);
    }
    vector<unique_ptr<Expression>> alternatives;
    const idx_t group_size = rows.empty() ? 1 : 1 + (rows.size() - 1) / MAX_FILTER_TERMS;
    if (group_size > 1)
    {
        std::sort(rows.begin(), rows.end(), [](const auto& lhs, const auto& rhs)
        {
            return std::lexicographical_compare(lhs.begin(), lhs.end(), rhs.begin(), rhs.end(), KeyLess);
        });
    }
    for (idx_t begin = 0; begin < rows.size();)
    {
        const idx_t end = begin + std::min<idx_t>(group_size, rows.size() - begin);
        vector<unique_ptr<Expression>> terms;
        for (idx_t i = 0; i < keys.size(); ++i)
        {
            terms.push_back(AxisEnvelope(keys[i], i, rows, begin, end));
        }
        alternatives.push_back(BoundConjunctionExpression::Create(ExpressionType::CONJUNCTION_AND, std::move(terms)));
        begin = end;
    }
    for (idx_t i = 0; i < keys.size(); ++i)
    {
        const auto& key = keys[i];
        if (!key.preserve_cast_errors)
        {
            continue;
        }
        if (!key.compression_offset.IsNull())
        {
            alternatives.push_back(Compare(key, i, ExpressionType::COMPARE_LESSTHAN, key.compression_offset));
            alternatives.push_back(Compare(key, i, ExpressionType::COMPARE_GREATERTHAN, key.compression_upper));
        }
        else
        {
            alternatives.push_back(IsNull(BoundCastExpression::AddDefaultCastToType(
                make_uniq<BoundReferenceExpression>(key.storage_type, i), key.type, true)));
        }
    }
    auto predicate = alternatives.empty()
        ? unique_ptr<Expression>(make_uniq<BoundConstantExpression>(Value::BOOLEAN(false)))
        : BoundConjunctionExpression::Create(ExpressionType::CONJUNCTION_OR, std::move(alternatives));
    return make_uniq<ExpressionFilter>(std::move(predicate), std::move(positions));
}

}

GraphSelectionScan::GraphSelectionScan(PhysicalPlan& plan, PhysicalTableScan& scan, GraphKeyCollector& collector_p,
                                       vector<GraphSelectionKey> keys_p)
    : PhysicalTableScan(plan, std::move(scan.types), std::move(scan.function), std::move(scan.bind_data),
                        std::move(scan.returned_types), std::move(scan.column_ids), std::move(scan.projection_ids),
                        std::move(scan.names), std::move(scan.table_filters), scan.estimated_cardinality,
                        std::move(scan.extra_info), std::move(scan.parameters), std::move(scan.virtual_columns)),
      collector(collector_p), keys(std::move(keys_p)),
      original_global(function.init_global), original_local(function.init_local)
{
    dynamic_filters = std::move(scan.dynamic_filters);
    function.init_global = InitGlobal;
    if (original_local)
    {
        function.init_local = InitLocal;
    }
}

void GraphSelectionScan::BuildPipelines(Pipeline& current, MetaPipeline& meta_pipeline)
{
    PhysicalTableScan::BuildPipelines(current, meta_pipeline);
    op_state = make_uniq<ScanSelectionState>();
}

InsertionOrderPreservingMap<string> GraphSelectionScan::ParamsToString() const
{
    auto result = PhysicalTableScan::ParamsToString();
    result["Graph Selection"] = "Composite key selection";
    if (op_state)
    {
        const auto& state = op_state->Cast<ScanSelectionState>();
        const auto count = state.key_count.load(std::memory_order_acquire);
        if (count != DConstants::INVALID_INDEX)
        {
            result["Graph Runtime Keys"] = std::to_string(count);
        }
        if (const auto* mode = state.mode.load(std::memory_order_acquire))
        {
            result["Graph Filter Mode"] = mode;
        }
    }
    return result;
}

unique_ptr<GlobalTableFunctionState> GraphSelectionScan::InitGlobal(ClientContext& context,
                                                                    TableFunctionInitInput& input)
{
    if (!input.op)
    {
        throw InternalException("Graph selection scan requires its physical operator");
    }
    const auto& scan = static_cast<const GraphSelectionScan&>(*input.op);
    if (!scan.op_state)
    {
        return scan.original_global(context, input);
    }
    auto& state = scan.op_state->Cast<ScanSelectionState>();
    if (!state.filters)
    {
        GraphKeyRows rows;
        bool budget_exceeded = false;
        if (scan.collector.ReadKeys(rows, budget_exceeded))
        {
            state.filters = input.filters ? input.filters->Copy() : make_uniq<TableFilterSet>();
            const bool guarded = std::any_of(scan.keys.begin(), scan.keys.end(),
                                             [](const auto& key) { return key.preserve_cast_errors; });
            const bool root = scan.function.GetName() == "read_root_dataset";
            const bool nullable = std::any_of(rows.begin(), rows.end(), [](const auto& row)
            {
                return std::any_of(row.begin(), row.end(), [](const Value& value) { return value.IsNull(); });
            });
            if (root && !guarded && !nullable)
            {
                state.runtime_bind = RootEntrySelection(*input.bind_data, scan.keys, rows);
            }
            if (state.runtime_bind && rows.size() > MAX_FILTER_TERMS)
            {
                state.mode = "root addresses";
            }
            else if (!root && rows.size() > MAX_FILTER_TERMS &&
                     rows.size() >= scan.estimated_cardinality / 8)
            {
                state.mode = "cost fallback";
            }
            else
            {
                state.mode = rows.size() <= MAX_FILTER_TERMS ? "exact tuples" : "bounded envelopes";
                state.filters->PushMultiColumnFilter(TupleFilter(scan.keys, rows));
            }
            state.key_count.store(rows.size(), std::memory_order_release);
        }
        else
        {
            state.mode.store(budget_exceeded ? "budget fallback" : "collector unavailable", std::memory_order_release);
        }
    }
    if (state.filters)
    {
        input.filters = state.filters.get();
    }
    if (state.runtime_bind)
    {
        input.bind_data = state.runtime_bind.get();
    }
    return scan.original_global(context, input);
}

unique_ptr<LocalTableFunctionState> GraphSelectionScan::InitLocal(ExecutionContext& context,
                                                                  TableFunctionInitInput& input,
                                                                  GlobalTableFunctionState* global)
{
    if (!input.op)
    {
        throw InternalException("Graph selection scan requires its physical operator");
    }
    const auto& scan = static_cast<const GraphSelectionScan&>(*input.op);
    if (!scan.op_state)
    {
        return scan.original_local(context, input, global);
    }
    auto& state = scan.op_state->Cast<ScanSelectionState>();
    if (state.filters)
    {
        input.filters = state.filters.get();
    }
    if (state.runtime_bind)
    {
        input.bind_data = state.runtime_bind.get();
    }
    return scan.original_local(context, input, global);
}
}
