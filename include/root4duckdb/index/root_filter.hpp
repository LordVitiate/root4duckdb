#ifndef ROOT4DUCKDB_INDEX_ROOT_FILTER_HPP
#define ROOT4DUCKDB_INDEX_ROOT_FILTER_HPP

#include "root4duckdb/reader/root_scalar_actual.hpp"
#include "root4duckdb/core/root_entry_intervals.hpp"

#include "duckdb/common/enums/expression_type.hpp"
#include "duckdb/common/types/value.hpp"
#include "duckdb/planner/table_filter_set.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb
{
class ClientContext;
class ExpressionExecutor;
class Expression;
class ExpressionFilter;
class TableFilter;
class LogicalGet;

namespace rootlake
{

bool RootIsColumnReference(const Expression& expression);
bool RootIsComparison(ExpressionType type);
ExpressionType RootReverseComparison(ExpressionType type);

/// One filter binding whose owner is the copied scan-level TableFilterSet.
struct RootMultiColumnFilterBinding
{
    const Expression* expression;
    std::vector<idx_t> columns;
};

struct RootFilterBinding
{
    idx_t column_id;
    const TableFilter* filter;
};

template <typename Column, typename IsEntryScoped>
void PartitionRootRowFilters(const TableFilterSet& filters, const std::vector<Column>& scan_columns,
                             IsEntryScoped&& is_entry_scoped, std::vector<RootFilterBinding>& entry_filters,
                             std::vector<RootFilterBinding>& element_filters);

/// Conservative inclusive range extracted from an unsigned filter.
struct RootUnsignedFilterRange
{
    bool known = false;
    bool impossible = false;
    uint64_t lower = 0;
    uint64_t upper = std::numeric_limits<uint64_t>::max();
    std::optional<std::vector<EntryInterval>> entries;
};

/// Unwraps DuckDB's metadata-only optional table filters without executing them.
/// Returns nullptr when no safe expression is available.
const Expression* RootFilterMetadataExpression(const TableFilter& filter);

/// Extracts event/source bounds without rejecting uncertain filters.
RootUnsignedFilterRange ExtractRootUnsignedRange(const TableFilter& filter);
RootUnsignedFilterRange IntersectRootUnsignedRanges(const RootUnsignedFilterRange& left,
                                                   const RootUnsignedFilterRange& right);
RootUnsignedFilterRange CollectRootUnsignedRange(const LogicalGet& get, column_t column,
                                                const vector<unique_ptr<Expression>>& filters);

/// Evaluates DuckDB filters against scalar ROOT values.
class RootFilterEvaluator
{
  public:
    RootFilterEvaluator();
    RootFilterEvaluator(const RootFilterEvaluator&) = delete;
    RootFilterEvaluator& operator=(const RootFilterEvaluator&) = delete;
    ~RootFilterEvaluator();
    RootFilterEvaluator(RootFilterEvaluator&&) noexcept;
    RootFilterEvaluator& operator=(RootFilterEvaluator&&) noexcept;

    /// Evaluates one bound filter against one exact scalar.
    bool Evaluate(ClientContext& context, const TableFilter& filter, const RootScalarActual& actual);
    bool EvaluateExpression(ClientContext& context, const Expression& expression,
                            const std::vector<RootScalarActual>& actuals);
    void EvaluateBatch(ClientContext& context, const TableFilter& filter,
                       const std::vector<RootScalarActual>& actuals, std::vector<idx_t>& positions);

  private:
    class Impl;
    std::unique_ptr<Impl> impl;
};

template <typename ScanColumns, typename ResolveScalar>
bool EvaluateRootScanFilters(ClientContext& context, RootFilterEvaluator& evaluator, const TableFilterSet& filters,
                             const ScanColumns& scan_columns, ResolveScalar&& resolve);

template <typename ResolveScalar>
bool EvaluateRootRowFilters(ClientContext& context, RootFilterEvaluator& evaluator,
                            const std::vector<RootFilterBinding>& filters, ResolveScalar&& resolve);

} // namespace rootlake
} // namespace duckdb

#include "root4duckdb/index/root_filter.tpp"

#endif
