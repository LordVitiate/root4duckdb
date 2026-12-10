#include "root4duckdb/dataset/root_dataset_execution.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_structural_filter.hpp"
#include "root4duckdb/dataset/root_dataset_local_state.hpp"
#include "root4duckdb/dataset/root_path_predicates.hpp"
#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/reader/root_offset_value_reader.hpp"
#include "root4duckdb/reader/root_read_result.hpp"
#include "duckdb/planner/filter/expression_filter.hpp"
#include "duckdb/planner/table_filter.hpp"

#include <algorithm>
#include <cstddef>

namespace duckdb::rootlake
{
const SelectionSpanSet* RootEntryCoordinateSelection::Find(const std::string& source, uint64_t entry,
                                                           uint64_t event) const
{
    if (by_event)
    {
        const auto found = events.find(event);
        return found == events.end() ? nullptr : &found->second;
    }
    const auto file = files.find(by_source ? source : std::string());
    if (file == files.end())
    {
        return nullptr;
    }
    const auto found = file->second.find(by_entry ? entry : 0);
    return found == file->second.end() ? nullptr : &found->second;
}
}

namespace duckdb::rootlake::dataset_execution
{

void PrepareStructuralSelection(ClientContext& context, const DatasetBindData& bind,
                                const DatasetGlobalState& global, DatasetLocalState& local)
{
    if (local.structural_selection_initialized)
    {
        return;
    }
    local.structural_selection_initialized = true;
    if (!global.structural_selection_active && bind.structural_filters.empty())
    {
        return;
    }
    local.structural_index_predicates.resize(global.element_filters.size());
    for (idx_t i = 0; i < global.element_filters.size(); ++i)
    {
        const auto& binding = global.element_filters[i];
        if (binding.column_id == 0 || binding.column_id > bind.index_names.size())
        {
            continue;
        }
        if (local.filter_evaluator.Evaluate(context, *binding.filter, RootScalarActual::Index(std::nullopt)))
        {
            continue;
        }
        auto predicate = CreateRootStructuralIndexPredicate(context, *binding.filter, local.filter_evaluator);
        const auto& expression = binding.filter->Cast<ExpressionFilter>().expr;
        if (expression && RootFilterMetadataExpression(*binding.filter) == expression.get() &&
            !expression->CanThrow() && !expression->IsVolatile() && !expression->HasParameter())
        {
            local.structural_index_predicates[i] = predicate;
        }
        local.structural_selection =
            local.structural_selection.RestrictAxis(binding.column_id - 1, std::move(predicate));
    }
    for (const auto& binding : bind.structural_filters)
    {
        local.structural_selection = local.structural_selection.RestrictCoordinates(
            CreateRootCoordinatePredicate(context, *binding.expression, binding.axes, local.filter_evaluator));
    }
    for (const auto& binding : global.multi_column_filters)
    {
        if (binding.columns.empty() || !std::all_of(binding.columns.begin(), binding.columns.end(),
            [&](idx_t col) { return col > 0 && col <= bind.index_names.size(); }))
        {
            continue;
        }
        std::vector<idx_t> axes;
        axes.reserve(binding.columns.size());
        for (const auto column : binding.columns)
        {
            axes.push_back(column - 1);
        }
        local.structural_selection = local.structural_selection.RestrictCoordinates(
            CreateRootCoordinatePredicate(context, *binding.expression, std::move(axes), local.filter_evaluator));
    }
}

bool PassesPathPredicates(const DatasetBindData& bind, DatasetLocalState& local,
                                               RootEntryReader& object_entry, uint64_t entry)
{
    local.entry_selection = SelectionSpanSet::All();
    local.entry_selection_active = false;
    if (bind.path_predicates.empty())
    {
        return true;
    }
    local.predicate_buffers.resize(bind.path_predicates.size());
    const auto target_depth = static_cast<size_t>(local.path_reader.IndexDepth());
    for (idx_t predicate_index = 0; predicate_index < bind.path_predicates.size(); ++predicate_index)
    {
        const auto& predicate = bind.path_predicates[predicate_index];
        auto& predicate_reader = local.predicate_readers[predicate_index];
        auto& predicate_values = local.predicate_buffers[predicate_index];
        predicate_values.clear();
        local.predicate_indices.clear();
        bool serialized = false;
        if (predicate_reader.SerializedActive())
        {
            const auto strict_all = SelectionSpanSet::All();
            const auto read = predicate_reader.TryReadSerialized(entry, &object_entry, predicate_values,
                                                                 local.predicate_indices,
                                                                 predicate.select_matching_values,
                                                                 predicate.select_matching_values ? &strict_all
                                                                                                  : nullptr);
            serialized = read.Serialized();
        }
        if (!serialized)
        {
            if (predicate.select_matching_values)
            {
                throw IOException("matching path predicate requires serialized decoding: " + predicate.path);
            }
            void* object = object_entry.Read();
            if (!object)
            {
                return false;
            }
            ReadResult result;
            result.numbers.swap(predicate_values);
            OffsetValueReader::CollectDirect(object, local.predicate_levels[predicate_index], -1, 0, result);
            predicate_values.swap(result.numbers);
        }
        if (!predicate.select_matching_values)
        {
            if (!PathPredicateEventMatches(predicate, predicate_values))
            {
                return false;
            }
            continue;
        }
        local.entry_selection_active = true;
        const size_t depth = static_cast<size_t>(predicate_reader.IndexDepth());
        if (depth && (predicate_values.size() > local.predicate_indices.max_size() / depth ||
                      local.predicate_indices.size() != predicate_values.size() * depth))
        {
            throw IOException("matching path predicate has inconsistent structural indices: " + predicate.path);
        }
        std::vector<std::vector<int32_t>> selected;
        selected.reserve(predicate_values.size());
        for (size_t i = 0; i < predicate_values.size(); ++i)
        {
            if (!PathPredicateValueMatches(predicate, predicate_values[i]))
            {
                continue;
            }
            if (!depth)
            {
                selected.emplace_back();
                break;
            }
            const auto first = local.predicate_indices.begin() + static_cast<std::ptrdiff_t>(i * depth);
            selected.emplace_back(first, first + static_cast<std::ptrdiff_t>(depth));
        }
        if (selected.empty())
        {
            return false;
        }
        if (!depth)
        {
            continue;
        }
        auto matching = SelectionSpanSet::FromCoordinates(std::move(selected)).ProjectToDepth(target_depth);
        local.entry_selection = local.entry_selection.Intersect(matching);
        if (local.entry_selection.Empty())
        {
            return false;
        }
    }
    return true;
}

} // namespace duckdb::rootlake::dataset_execution
