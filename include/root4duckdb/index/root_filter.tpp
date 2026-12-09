namespace duckdb::rootlake
{

template <typename Column, typename IsEntryScoped>
void PartitionRootRowFilters(const TableFilterSet& filters, const std::vector<Column>& scan_columns,
                             IsEntryScoped&& is_entry_scoped, std::vector<RootFilterBinding>& entry_filters,
                             std::vector<RootFilterBinding>& element_filters)
{
    for (const auto& item : filters)
    {
        const idx_t position = item.GetIndex().GetIndex();
        if (position >= scan_columns.size())
        {
            continue;
        }
        const idx_t column = static_cast<idx_t>(scan_columns[position]);
        const RootFilterBinding binding{column, &item.Filter()};
        auto& destination = is_entry_scoped(column) ? entry_filters : element_filters;
        destination.push_back(binding);
    }
}

template <typename ScanColumns, typename ResolveScalar>
bool EvaluateRootScanFilters(ClientContext& context, RootFilterEvaluator& evaluator, const TableFilterSet& filters,
                             const ScanColumns& scan_columns, ResolveScalar&& resolve)
{
    for (const auto& filter : filters)
    {
        const auto position = filter.GetIndex().GetIndex();
        if (position < scan_columns.size() && !evaluator.Evaluate(context, filter.Filter(),
                                                                  resolve(scan_columns[position])))
        {
            return false;
        }
    }
    return true;
}

template <typename ResolveScalar>
bool EvaluateRootRowFilters(ClientContext& context, RootFilterEvaluator& evaluator,
                            const std::vector<RootFilterBinding>& filters, ResolveScalar&& resolve)
{
    for (const auto& binding : filters)
    {
        if (!evaluator.Evaluate(context, *binding.filter, resolve(binding.column_id)))
        {
            return false;
        }
    }
    return true;
}

} // namespace duckdb::rootlake
