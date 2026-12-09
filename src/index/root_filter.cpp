#include "root4duckdb/index/root_filter.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/execution/expression_executor.hpp"
#include "duckdb/planner/filter/expression_filter.hpp"
#include "duckdb/planner/filter/table_filter_functions.hpp"
#include "duckdb/planner/expression/bound_constant_expression.hpp"
#include "duckdb/planner/expression/bound_conjunction_expression.hpp"
#include "duckdb/planner/expression/bound_function_expression.hpp"
#include "duckdb/planner/expression/bound_operator_expression.hpp"
#include "duckdb/planner/table_filter.hpp"
#include "duckdb/planner/expression/bound_columnref_expression.hpp"
#include "duckdb/planner/operator/logical_get.hpp"

#include <algorithm>
#include <functional>
#include <limits>

namespace duckdb::rootlake
{

static const ExpressionFilter& RequireExpressionFilter(const TableFilter& filter)
{
    if (filter.filter_type != TableFilterType::EXPRESSION_FILTER)
    {
        throw InternalException("ROOT scalar filter requires DuckDB 2.0 ExpressionFilter");
    }
    return filter.Cast<ExpressionFilter>();
}

const Expression* RootFilterMetadataExpression(const TableFilter& filter)
{
    const auto& root = RequireExpressionFilter(filter);
    const Expression* expression = root.expr.get();
    // In DuckDB 2.0 a non-dense IN reaches scans wrapped in a metadata-only
    // optional filter. Its real expression lives in FunctionData, not in
    // the function's visible argument list.
    // Unwrap for conservative metadata pruning ONLY. Row evaluation retains
    // DuckDB's optional-filter semantics: optional filters always pass.
    for (idx_t depth = 0; expression && depth < 16; ++depth)
    {
        if (expression->GetExpressionClass() != ExpressionClass::BOUND_FUNCTION)
        {
            return expression;
        }
        const auto& function = expression->Cast<BoundFunctionExpression>();
        if (function.Function().GetName() == OptionalFilterScalarFun::NAME)
        {
            if (!function.BindInfo())
            {
                return nullptr;
            }
            expression = function.BindInfo()->Cast<OptionalFilterFunctionData>().child_filter_expr.get();
        }
        else if (function.Function().GetName() == SelectivityOptionalFilterScalarFun::NAME)
        {
            if (!function.BindInfo())
            {
                return nullptr;
            }
            expression = function.BindInfo()->Cast<SelectivityOptionalFilterFunctionData>().child_filter_expr.get();
        }
        else
        {
            return expression;
        }
    }
    return nullptr;
}

bool RootIsColumnReference(const Expression& expression)
{
    return expression.GetExpressionClass() == ExpressionClass::BOUND_REF ||
           expression.GetExpressionClass() == ExpressionClass::BOUND_COLUMN_REF;
}

bool RootIsComparison(ExpressionType type)
{
    switch (type)
    {
    case ExpressionType::COMPARE_EQUAL:
    case ExpressionType::COMPARE_NOTEQUAL:
    case ExpressionType::COMPARE_LESSTHAN:
    case ExpressionType::COMPARE_LESSTHANOREQUALTO:
    case ExpressionType::COMPARE_GREATERTHAN:
    case ExpressionType::COMPARE_GREATERTHANOREQUALTO:
        return true;
    default:
        return false;
    }
}

ExpressionType RootReverseComparison(ExpressionType type)
{
    switch (type)
    {
    case ExpressionType::COMPARE_LESSTHAN:
        return ExpressionType::COMPARE_GREATERTHAN;
    case ExpressionType::COMPARE_LESSTHANOREQUALTO:
        return ExpressionType::COMPARE_GREATERTHANOREQUALTO;
    case ExpressionType::COMPARE_GREATERTHAN:
        return ExpressionType::COMPARE_LESSTHAN;
    case ExpressionType::COMPARE_GREATERTHANOREQUALTO:
        return ExpressionType::COMPARE_LESSTHANOREQUALTO;
    default:
        return type;
    }
}

class RootFilterEvaluator::Impl
{
  public:
    bool Evaluate(ClientContext& context, const TableFilter& filter, const RootScalarActual& actual)
    {
        DataChunk input;
        input.data.emplace_back(actual.ToValue(), count_t(1));
        SelectionVector selection(1);
        return Executor(context, filter).SelectExpression(input, selection) > 0;
    }

    bool EvaluateExpression(ClientContext& context, const Expression& expression,
                            const std::vector<RootScalarActual>& actuals)
    {
        duckdb::vector<LogicalType> types;
        types.reserve(actuals.size());
        for (const auto& actual : actuals)
        {
            types.push_back(actual.type);
        }
        DataChunk input;
        input.Initialize(context, types, 1);
        for (idx_t i = 0; i < actuals.size(); ++i)
        {
            input.data[i].SetValue(0, actuals[i].ToValue());
        }
        input.SetCardinalityUnsafe(1);
        SelectionVector selected(1);
        return Executor(context, expression).SelectExpression(input, selected) != 0;
    }

    void EvaluateBatch(ClientContext& context, const TableFilter& filter,
                       const std::vector<RootScalarActual>& actuals, std::vector<idx_t>& positions)
    {
        positions.clear();
        if (actuals.empty())
        {
            return;
        }
        if (actuals.size() > STANDARD_VECTOR_SIZE)
        {
            throw IOException("ROOT filter batch exceeds DuckDB vector capacity");
        }
        const auto& type = actuals.front().type;
        DataChunk input;
        input.Initialize(context, {type}, static_cast<idx_t>(actuals.size()));
        for (idx_t i = 0; i < actuals.size(); ++i)
        {
            if (actuals[i].type != type)
            {
                throw IOException("ROOT filter batch contains incompatible scalar types");
            }
            input.data[0].SetValue(i, actuals[i].ToValue());
        }
        input.SetCardinalityUnsafe(static_cast<idx_t>(actuals.size()));
        SelectionVector selected(static_cast<idx_t>(actuals.size()));
        const auto count = Executor(context, filter).SelectExpression(input, selected);
        positions.reserve(count);
        for (idx_t i = 0; i < count; ++i)
        {
            positions.push_back(selected.get_index(i));
        }
    }

  private:
    ExpressionExecutor& Executor(ClientContext& context, const TableFilter& filter)
    {
        return Executor(context, *RequireExpressionFilter(filter).expr);
    }

    ExpressionExecutor& Executor(ClientContext& context, const Expression& expression)
    {
        auto it = expression_executors.find(&expression);
        if (it == expression_executors.end())
        {
            it = expression_executors.emplace(&expression, make_uniq<ExpressionExecutor>(context, expression)).first;
        }
        return *it->second;
    }

    std::unordered_map<const Expression*, unique_ptr<ExpressionExecutor>> expression_executors;
};

RootFilterEvaluator::RootFilterEvaluator() : impl(std::make_unique<Impl>())
{
}
RootFilterEvaluator::~RootFilterEvaluator() = default;
RootFilterEvaluator::RootFilterEvaluator(RootFilterEvaluator&&) noexcept = default;
RootFilterEvaluator& RootFilterEvaluator::operator=(RootFilterEvaluator&&) noexcept = default;

bool RootFilterEvaluator::Evaluate(ClientContext& context, const TableFilter& filter, const RootScalarActual& actual)
{
    return impl->Evaluate(context, filter, actual);
}

bool RootFilterEvaluator::EvaluateExpression(ClientContext& context, const Expression& expression,
                                             const std::vector<RootScalarActual>& actuals)
{
    return impl->EvaluateExpression(context, expression, actuals);
}

void RootFilterEvaluator::EvaluateBatch(ClientContext& context, const TableFilter& filter,
                                        const std::vector<RootScalarActual>& actuals, std::vector<idx_t>& positions)
{
    impl->EvaluateBatch(context, filter, actuals, positions);
}

namespace
{

static std::optional<uint64_t> FilterConstantAsUInt64(const Value& value)
{
    if (value.IsNull() || !value.type().IsIntegral())
    {
        // A lossy floating-point to unsigned cast must not narrow entry ranges.
        return std::nullopt;
    }
    try
    {
        return value.DefaultCastAs(LogicalType::UBIGINT).GetValue<uint64_t>();
    }
    catch (const Exception&)
    {
        return std::nullopt;
    }
}

static RootUnsignedFilterRange ComparisonRange(ExpressionType type, const Value& constant)
{
    RootUnsignedFilterRange result;
    const auto value = FilterConstantAsUInt64(constant);
    if (!value)
    {
        if (constant.IsNull() || !constant.type().IsIntegral())
        {
            return result;
        }
        const auto text = constant.ToString();
        if (text.empty() || text.front() != '-')
        {
            return result;
        }
        switch (type)
        {
        case ExpressionType::COMPARE_EQUAL:
        case ExpressionType::COMPARE_LESSTHAN:
        case ExpressionType::COMPARE_LESSTHANOREQUALTO:
            result.known = result.impossible = true;
            break;
        case ExpressionType::COMPARE_GREATERTHAN:
        case ExpressionType::COMPARE_GREATERTHANOREQUALTO:
            result.known = true;
            break;
        default:
            break;
        }
        return result;
    }
    result.known = true;
    switch (type)
    {
    case ExpressionType::COMPARE_EQUAL:
        result.lower = result.upper = *value;
        break;
    case ExpressionType::COMPARE_LESSTHAN:
        if (*value == 0)
        {
            result.impossible = true;
        }
        else
        {
            result.upper = *value - 1;
        }
        break;
    case ExpressionType::COMPARE_LESSTHANOREQUALTO:
        result.upper = *value;
        break;
    case ExpressionType::COMPARE_GREATERTHAN:
        if (*value == std::numeric_limits<uint64_t>::max())
        {
            result.impossible = true;
        }
        else
        {
            result.lower = *value + 1;
        }
        break;
    case ExpressionType::COMPARE_GREATERTHANOREQUALTO:
        result.lower = *value;
        break;
    default:
        result.known = false;
        break;
    }
    return result;
}

} // namespace

RootUnsignedFilterRange IntersectRootUnsignedRanges(const RootUnsignedFilterRange& left,
                                               const RootUnsignedFilterRange& right)
{
    if (!left.known)
    {
        return right;
    }
    if (!right.known)
    {
        return left;
    }
    RootUnsignedFilterRange result;
    result.known = true;
    result.impossible = left.impossible || right.impossible;
    if (!result.impossible)
    {
        result.lower = std::max(left.lower, right.lower);
        result.upper = std::min(left.upper, right.upper);
        result.impossible = result.lower > result.upper;
        if (left.entries && right.entries)
        {
            result.entries = IntersectIntervals(*left.entries, *right.entries);
            result.impossible = result.impossible || result.entries->empty();
        }
        else
        {
            result.entries = left.entries ? left.entries : right.entries;
        }
        if (result.entries && !result.impossible)
        {
            const auto end = result.upper == std::numeric_limits<uint64_t>::max() ? result.upper : result.upper + 1;
            *result.entries = IntersectIntervals(*result.entries, {{result.lower, end}});
            result.impossible = result.entries->empty();
            if (!result.impossible)
            {
                result.lower = result.entries->front().begin;
                result.upper = result.entries->back().end - 1;
            }
        }
    }
    return result;
}

namespace
{

static RootUnsignedFilterRange UnionRanges(const RootUnsignedFilterRange& left, const RootUnsignedFilterRange& right)
{
    RootUnsignedFilterRange result;
    if (!left.known || !right.known)
    {
        return result;
    }
    result.known = true;
    if (left.impossible)
    {
        return right;
    }
    if (right.impossible)
    {
        return left;
    }
    result.lower = std::min(left.lower, right.lower);
    result.upper = std::max(left.upper, right.upper);
    if (left.upper != std::numeric_limits<uint64_t>::max() &&
        right.upper != std::numeric_limits<uint64_t>::max())
    {
        result.entries = left.entries ? *left.entries : std::vector<EntryInterval>{{left.lower, left.upper + 1}};
        if (right.entries)
        {
            result.entries->insert(result.entries->end(), right.entries->begin(), right.entries->end());
        }
        else
        {
            result.entries->push_back({right.lower, right.upper + 1});
        }
        NormalizeIntervals(*result.entries);
    }
    return result;
}

using ColumnMatcher = std::function<bool(const Expression&)>;

static bool MatchesUnsignedColumn(const Expression& expression, const ColumnMatcher& matches)
{
    if (matches(expression))
    {
        return true;
    }
    if (expression.GetExpressionClass() != ExpressionClass::BOUND_FUNCTION ||
        expression.GetExpressionType() != ExpressionType::OPERATOR_CAST)
    {
        return false;
    }
    const auto& args = expression.Cast<BoundFunctionExpression>().GetChildren();
    if (args.size() != 1 || !args[0])
    {
        return false;
    }
    const auto& from = args[0]->GetReturnType();
    const auto& to = expression.GetReturnType();
    return (from == to || (to == LogicalType::HUGEINT &&
            (from == LogicalType::BIGINT || from == LogicalType::UBIGINT))) &&
           MatchesUnsignedColumn(*args[0], matches);
}

static RootUnsignedFilterRange ExtractUnsignedExpressionRange(const Expression& expression,
                                                              const ColumnMatcher& matches)
{
    RootUnsignedFilterRange unknown;
    if (expression.GetExpressionClass() == ExpressionClass::BOUND_FUNCTION &&
        RootIsComparison(expression.GetExpressionType()))
    {
        const auto& args = expression.Cast<BoundFunctionExpression>().GetChildren();
        if (args.size() != 2)
        {
            return unknown;
        }
        const Expression* constant = nullptr;
        auto type = expression.GetExpressionType();
        if (MatchesUnsignedColumn(*args[0], matches) &&
            args[1]->GetExpressionClass() == ExpressionClass::BOUND_CONSTANT)
        {
            constant = args[1].get();
        }
        else if (MatchesUnsignedColumn(*args[1], matches) &&
                 args[0]->GetExpressionClass() == ExpressionClass::BOUND_CONSTANT)
        {
            constant = args[0].get();
            type = RootReverseComparison(type);
        }
        return constant ? ComparisonRange(type, constant->Cast<BoundConstantExpression>().GetValue()) : unknown;
    }

    if (expression.GetExpressionType() == ExpressionType::COMPARE_BETWEEN &&
        expression.GetExpressionClass() == ExpressionClass::BOUND_FUNCTION)
    {
        const auto& between = expression.Cast<BoundFunctionExpression>();
        const auto& args = between.GetChildren();
        if (args.size() != 3 || !MatchesUnsignedColumn(*args[0], matches))
        {
            return unknown;
        }
        const auto& lower = *args[1];
        const auto& upper = *args[2];
        if (lower.GetExpressionClass() != ExpressionClass::BOUND_CONSTANT ||
            upper.GetExpressionClass() != ExpressionClass::BOUND_CONSTANT)
        {
            return unknown;
        }
        return IntersectRootUnsignedRanges(ComparisonRange(ExpressionType::COMPARE_GREATERTHANOREQUALTO,
                                               lower.Cast<BoundConstantExpression>().GetValue()),
                               ComparisonRange(ExpressionType::COMPARE_LESSTHANOREQUALTO,
                                               upper.Cast<BoundConstantExpression>().GetValue()));
    }

    if (expression.GetExpressionClass() == ExpressionClass::BOUND_OPERATOR &&
        expression.GetExpressionType() == ExpressionType::COMPARE_IN)
    {
        const auto& children = expression.Cast<BoundOperatorExpression>().GetChildren();
        if (children.empty() || !MatchesUnsignedColumn(*children[0], matches))
        {
            return unknown;
        }
        RootUnsignedFilterRange result;
        result.known = true;
        result.impossible = true;
        std::vector<EntryInterval> entries;
        bool representable = true;
        for (idx_t i = 1; i < children.size(); ++i)
        {
            if (children[i]->GetExpressionClass() != ExpressionClass::BOUND_CONSTANT)
            {
                return unknown;
            }
            const auto& constant = children[i]->Cast<BoundConstantExpression>().GetValue();
            if (constant.IsNull())
            {
                continue;
            }
            const auto candidate = ComparisonRange(ExpressionType::COMPARE_EQUAL, constant);
            if (!candidate.known)
            {
                return unknown;
            }
            if (candidate.impossible)
            {
                continue;
            }
            if (result.impossible)
            {
                result = candidate;
            }
            else
            {
                result.lower = std::min(result.lower, candidate.lower);
                result.upper = std::max(result.upper, candidate.upper);
            }
            if (candidate.upper == std::numeric_limits<uint64_t>::max())
            {
                representable = false;
            }
            else
            {
                entries.push_back({candidate.lower, candidate.upper + 1});
            }
        }
        if (representable)
        {
            NormalizeIntervals(entries);
            result.entries = std::move(entries);
        }
        return result;
    }

    if (expression.GetExpressionClass() == ExpressionClass::BOUND_CONJUNCTION)
    {
        const auto& conjunction = expression.Cast<BoundConjunctionExpression>();
        const auto type = conjunction.GetExpressionType();
        if (type != ExpressionType::CONJUNCTION_AND && type != ExpressionType::CONJUNCTION_OR)
        {
            return unknown;
        }
        RootUnsignedFilterRange combined;
        bool first = true;
        for (const auto& child : conjunction.GetChildren())
        {
            if (!child)
            {
                return unknown;
            }
            const auto candidate = ExtractUnsignedExpressionRange(*child, matches);
            if (first)
            {
                combined = candidate;
                first = false;
            }
            else
            {
                combined = type == ExpressionType::CONJUNCTION_AND ? IntersectRootUnsignedRanges(combined, candidate)
                                                                   : UnionRanges(combined, candidate);
            }
        }
        return first ? unknown : combined;
    }
    return unknown;
}

} // namespace

RootUnsignedFilterRange ExtractRootUnsignedRange(const TableFilter& filter)
{
    const auto* expression = RootFilterMetadataExpression(filter);
    // An unrecognized expression disables range pruning; it never rejects rows.
    return expression ? ExtractUnsignedExpressionRange(*expression, RootIsColumnReference) : RootUnsignedFilterRange{};
}

RootUnsignedFilterRange CollectRootUnsignedRange(const LogicalGet& get, column_t column,
                                                const vector<unique_ptr<Expression>>& filters)
{
    const ColumnMatcher matches = [&](const Expression& expression)
    {
        if (expression.GetExpressionClass() != ExpressionClass::BOUND_COLUMN_REF)
        {
            return false;
        }
        const auto& binding = expression.Cast<BoundColumnRefExpression>().Binding();
        const auto& columns = get.GetColumnIds();
        if (binding.table_index != get.table_index || binding.column_index >= columns.size())
        {
            return false;
        }
        const auto& index = columns[binding.column_index];
        return index.HasPrimaryIndex() && !index.IsVirtualColumn() && index.GetPrimaryIndex() == column;
    };
    RootUnsignedFilterRange result;
    for (const auto& filter : filters)
    {
        if (filter)
        {
            result = IntersectRootUnsignedRanges(result, ExtractUnsignedExpressionRange(*filter, matches));
        }
    }
    return result;
}

} // namespace duckdb::rootlake
