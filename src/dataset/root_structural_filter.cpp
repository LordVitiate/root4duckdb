#include "root4duckdb/dataset/root_structural_filter.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "duckdb/common/constants.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "duckdb/planner/operator/logical_get.hpp"
#include "duckdb/planner/expression/bound_columnref_expression.hpp"
#include "duckdb/planner/expression/bound_reference_expression.hpp"
#include "duckdb/planner/expression_iterator.hpp"


#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace duckdb::rootlake
{
namespace
{
class RootCoordinatePredicate final : public SelectionSpanSet::CoordinatePredicate
{
  public:
    RootCoordinatePredicate(ClientContext& context, const Expression& expression, std::vector<idx_t> axes,
                            RootFilterEvaluator& evaluator)
        : context(context), expression(expression), axes(std::move(axes)), evaluator(evaluator)
    {
        for (const auto axis : this->axes)
        {
            required_depth = std::max(required_depth, static_cast<size_t>(axis + 1));
        }
    }

    size_t RequiredDepth() const noexcept override { return required_depth; }

    bool Accept(const int32_t* indices, size_t count) const override
    {
        if (!indices || count < required_depth)
        {
            return false;
        }
        std::vector<RootScalarActual> input;
        input.reserve(axes.size());
        for (const auto axis : axes)
        {
            input.push_back(RootScalarActual::Index(indices[axis] >= 0 ? std::optional<int32_t>(indices[axis])
                                                                      : std::nullopt));
        }
        return evaluator.EvaluateExpression(context, expression, input);
    }

  private:
    ClientContext& context;
    const Expression& expression;
    std::vector<idx_t> axes;
    RootFilterEvaluator& evaluator;
    size_t required_depth = 0;
};

class RootStructuralIndexPredicate final : public SelectionSpanSet::IndexPredicate
{
  public:
    RootStructuralIndexPredicate(ClientContext& context, const TableFilter& filter, RootFilterEvaluator& evaluator)
        : context(context), filter(filter), evaluator(evaluator)
    {
    }

    bool Accept(uint64_t index) const override
    {
        if (index >= kIndexEnd)
        {
            return false;
        }
        EvaluateUpTo(index + 1);
        const auto it = std::lower_bound(ranges.begin(), ranges.end(), index,
                                         [](const auto& range, uint64_t value) { return range.end <= value; });
        return it != ranges.end() && it->begin <= index;
    }

    uint64_t Next(uint64_t start, uint64_t limit) const override
    {
        const auto end = std::min(limit, kIndexEnd);
        while (start < end)
        {
            if (evaluated <= start)
            {
                EvaluateUpTo(std::min(end, std::max(start + 1, evaluated + STANDARD_VECTOR_SIZE)));
            }
            const auto it = std::lower_bound(ranges.begin(), ranges.end(), start,
                                             [](const auto& range, uint64_t value) { return range.end <= value; });
            if (it != ranges.end() && it->begin < end)
            {
                return std::max(start, it->begin);
            }
            if (evaluated >= end)
            {
                break;
            }
            start = evaluated;
        }
        return limit;
    }

  private:
    static constexpr uint64_t kIndexEnd = static_cast<uint64_t>(std::numeric_limits<int32_t>::max()) + 1;

    void EvaluateUpTo(uint64_t end) const
    {
        while (evaluated < end)
        {
            const auto count = static_cast<idx_t>(std::min<uint64_t>(end - evaluated, STANDARD_VECTOR_SIZE));
            input.clear();
            input.reserve(count);
            for (idx_t i = 0; i < count; ++i)
            {
                input.push_back(
                    RootScalarActual::Signed(static_cast<int64_t>(evaluated + i), LogicalType::INTEGER));
            }
            evaluator.EvaluateBatch(context, filter, input, selected);
            for (const auto position : selected)
            {
                const auto index = evaluated + position;
                if (!ranges.empty() && ranges.back().end == index)
                {
                    ranges.back().end = index + 1;
                }
                else
                {
                    ranges.push_back({index, index + 1});
                }
            }
            evaluated += count;
        }
    }

    ClientContext& context;
    const TableFilter& filter;
    RootFilterEvaluator& evaluator;
    mutable uint64_t evaluated = 0;
    mutable std::vector<RootScalarActual> input;
    mutable std::vector<idx_t> selected;
    mutable std::vector<SelectionSpanSet::IndexRange> ranges;
};
} // namespace

std::shared_ptr<const SelectionSpanSet::IndexPredicate>
CreateRootStructuralIndexPredicate(ClientContext& context, const TableFilter& filter, RootFilterEvaluator& evaluator)
{
    return std::make_shared<RootStructuralIndexPredicate>(context, filter, evaluator);
}

std::shared_ptr<const SelectionSpanSet::CoordinatePredicate>
CreateRootCoordinatePredicate(ClientContext& context, const Expression& expression,
                              std::vector<idx_t> axes, RootFilterEvaluator& evaluator)
{
    return std::make_shared<RootCoordinatePredicate>(context, expression, std::move(axes), evaluator);
}

void CollectRootDatasetStructuralFilters(ClientContext&, LogicalGet& get, FunctionData* bind_data,
                                         vector<unique_ptr<Expression>>& filters)
{
    if (!bind_data)
    {
        return;
    }
    auto& bind = bind_data->Cast<DatasetBindData>();
    bind.entry_pruning = IntersectRootUnsignedRanges(
        bind.entry_pruning, CollectRootUnsignedRange(get, bind.entry_id_column, filters));
    bind.event_pruning = IntersectRootUnsignedRanges(bind.event_pruning, CollectRootUnsignedRange(get, 0, filters));
    bind.structural_filters.clear();
    for (const auto& filter : filters)
    {
        if (!filter || filter->CanThrow() || filter->IsVolatile() || filter->HasParameter())
        {
            continue;
        }
        std::vector<idx_t> positions;
        std::vector<idx_t> axes;
        bool valid = true;
        ExpressionIterator::VisitExpression<BoundColumnRefExpression>(*filter, [&](const auto& ref)
        {
            const auto& binding = ref.Binding();
            if (binding.table_index != get.table_index || binding.column_index >= get.GetColumnIds().size())
            {
                valid = false;
                return;
            }
            const auto& column = get.GetColumnIds()[binding.column_index];
            if (!column.HasPrimaryIndex() || column.IsVirtualColumn())
            {
                valid = false;
                return;
            }
            const auto logical = column.GetPrimaryIndex();
            if (logical == 0 || logical > bind.index_names.size())
            {
                valid = false;
                return;
            }
            if (std::find(positions.begin(), positions.end(), binding.column_index) == positions.end())
            {
                positions.push_back(binding.column_index);
                axes.push_back(logical - 1);
            }
        });
        if (!valid || positions.size() < 2)
        {
            continue;
        }
        auto expression = filter->Copy();
        ExpressionIterator::VisitExpressionMutable<BoundColumnRefExpression>(expression, [&](auto& ref, auto& node)
        {
            const auto it = std::find(positions.begin(), positions.end(), ref.Binding().column_index);
            const auto position = static_cast<idx_t>(it - positions.begin());
            node = make_uniq<BoundReferenceExpression>(ref.GetAlias(), ref.GetReturnType(), position);
        });
        bind.structural_filters.push_back({std::shared_ptr<const Expression>(expression.release()), std::move(axes)});
    }
}

} // namespace duckdb::rootlake
