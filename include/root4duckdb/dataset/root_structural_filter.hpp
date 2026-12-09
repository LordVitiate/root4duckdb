#ifndef ROOT4DUCKDB_DATASET_ROOT_STRUCTURAL_FILTER_HPP
#define ROOT4DUCKDB_DATASET_ROOT_STRUCTURAL_FILTER_HPP

#include "root4duckdb/serialized/root_selection_span_set.hpp"
#include "duckdb/function/table_function.hpp"

#include <memory>
#include <vector>

namespace duckdb
{
class ClientContext;
class TableFilter;
class Expression;
class LogicalGet;
class FunctionData;

namespace rootlake
{
class RootFilterEvaluator;

struct RootStructuralFilterBinding
{
    std::shared_ptr<const Expression> expression;
    std::vector<idx_t> axes;
};

void CollectRootDatasetStructuralFilters(ClientContext& context, LogicalGet& get, FunctionData* bind_data,
                                         vector<unique_ptr<Expression>>& filters);
std::shared_ptr<const SelectionSpanSet::CoordinatePredicate>
CreateRootCoordinatePredicate(ClientContext& context, const Expression& expression,
                              std::vector<idx_t> axes, RootFilterEvaluator& evaluator);

std::shared_ptr<const SelectionSpanSet::IndexPredicate>
CreateRootStructuralIndexPredicate(ClientContext& context, const TableFilter& filter, RootFilterEvaluator& evaluator);

} // namespace rootlake
} // namespace duckdb

#endif
