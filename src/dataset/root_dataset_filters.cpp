#include "root4duckdb/dataset/root_dataset_filters.hpp"

namespace duckdb::rootlake
{

optional_ptr<const TableFilter> FilterForFullColumn(const DatasetGlobalState& global, column_t full_column)
{
    if (!global.filters)
    {
        return nullptr;
    }
    for (const auto& entry : *global.filters)
    {
        const auto scan_position = entry.GetIndex().GetIndex();
        if (scan_position < global.scan_column_ids.size() && global.scan_column_ids[scan_position] == full_column)
        {
            return &entry.Filter();
        }
    }
    return nullptr;
}

bool PassesDatasetEntryFilters(ClientContext& context, DatasetLocalState& local, const DatasetBindData& bind,
                               const DatasetGlobalState& global, uint64_t entry_id)
{
    return EvaluateRootRowFilters(context, local.filter_evaluator, global.entry_filters,
                                  [&](idx_t column) -> RootScalarActual
                                  {
                                      if (column == 0)
                                      {
                                          const auto& file = global.file_plans[local.current_task.file_plan_idx];
                                          return RootScalarActual::Event(file.event_base + entry_id);
                                      }
                                      if (column == bind.entry_id_column)
                                      {
                                          return RootScalarActual::Event(entry_id);
                                      }
                                      if (column == bind.source_id_column)
                                      {
                                          return RootScalarActual::String(
                                              global.file_plans[local.current_task.file_plan_idx].file_id);
                                      }
                                      return RootScalarActual::Null(LogicalType::SQLNULL);
                                  });
}

static RootScalarActual DatasetPrimitiveActual(const LogicalType& type, const RootPrimitiveValue& value)
{
    switch (value.kind)
    {
    case RootPrimitiveKind::SIGNED:
        return RootScalarActual::Signed(value.signed_value, type);
    case RootPrimitiveKind::UNSIGNED:
        return RootScalarActual::Unsigned(value.unsigned_value, type);
    case RootPrimitiveKind::FLOATING:
        return RootScalarActual::Numeric(type, value.floating_value);
    }
    return RootScalarActual::Null(type);
}

static RootScalarActual DatasetRowActual(const DatasetBindData& bind, const DatasetLocalState& local, idx_t column,
                                         uint64_t event_fk, const RootPrimitiveValue& value,
                                         const int32_t* indices, idx_t index_count)
{
    if (column == 0)
    {
        return RootScalarActual::Event(event_fk);
    }
    if (column < bind.value_column)
    {
        const idx_t position = column - 1;
        return RootScalarActual::Index(position < index_count ? std::optional<int32_t>(indices[position])
                                                              : std::nullopt);
    }
    if (column == bind.value_column)
    {
        return DatasetPrimitiveActual(bind.value_type, value);
    }
    if (column == bind.source_id_column)
    {
        return RootScalarActual::String(local.value_source_id);
    }
    if (column == bind.entry_id_column)
    {
        return RootScalarActual::Event(local.value_entry_id);
    }
    return RootScalarActual::Null(LogicalType::SQLNULL);
}

static bool PassesMultiColumnFilters(ClientContext& context, DatasetLocalState& local, const DatasetBindData& bind,
                                    const DatasetGlobalState& global, uint64_t event_fk,
                                    const RootPrimitiveValue& value, const int32_t* indices, idx_t index_count)
{
    for (const auto& filter : global.multi_column_filters)
    {
        std::vector<RootScalarActual> columns;
        columns.reserve(filter.columns.size());
        for (const auto column : filter.columns)
        {
            columns.push_back(
                DatasetRowActual(bind, local, column, event_fk, value, indices, index_count));
        }
        if (!local.filter_evaluator.EvaluateExpression(context, *filter.expression, columns))
        {
            return false;
        }
    }
    return true;
}

bool PassesDatasetRowFilters(ClientContext& context, DatasetLocalState& local, const DatasetBindData& bind,
                            const DatasetGlobalState& global, uint64_t event_fk, const RootPrimitiveValue& value,
                            const int32_t* indices, idx_t index_count)
{
    if (global.graph_coordinates)
    {
        const auto* coordinates = global.graph_coordinates->Find(local.value_source_id, local.value_entry_id, event_fk);
        if (!coordinates || !coordinates->Accept(indices, index_count))
        {
            return false;
        }
    }
    for (idx_t i = 0; i < global.element_filters.size(); ++i)
    {
        const auto& binding = global.element_filters[i];
        if (i < local.structural_index_predicates.size() && local.structural_index_predicates[i] &&
            local.path_reader.SerializedActive() && indices && binding.column_id > 0 &&
            binding.column_id <= index_count && indices[binding.column_id - 1] >= 0)
        {
            if (!local.structural_index_predicates[i]->Accept(
                    static_cast<uint64_t>(indices[binding.column_id - 1])))
            {
                return false;
            }
        }
        else if (!local.filter_evaluator.Evaluate(context, *binding.filter,
                     DatasetRowActual(bind, local, binding.column_id, event_fk, value, indices, index_count)))
        {
            return false;
        }
    }
    return PassesMultiColumnFilters(context, local, bind, global, event_fk, value, indices, index_count);
}

} // namespace duckdb::rootlake
