#include "root4duckdb/direct/root_histogram_bind_strategy.hpp"
#include "root4duckdb/direct/root_file_inspect_context.hpp"
#include "root4duckdb/histogram/root_histogram_binder.hpp"

#include "duckdb/common/exception.hpp"

#include <utility>

namespace duckdb::rootlake::direct
{

bool RootHistogramBindStrategy::TryBind(RootFileInspectContext& context, RootScanBindData& bind_data,
                                        RootScanSchemaBuilder&, std::vector<std::string>& return_names,
                                        std::vector<LogicalType>& return_types) const
{
    if (!context.HasRequestedPath() || context.Path().Empty())
    {
        return false;
    }
    rootlake::RootHistogramBinding binding;
    std::unique_ptr<TH1> histogram;
    if (!rootlake::RootHistogramBinder().TryBind(context.File(), context.Path(), context.ExactObject(), binding,
                                                 histogram))
    {
        return false;
    }
    if (bind_data.IsMultiFile())
    {
        throw NotImplementedException(
            "ROOT histogram object mode currently accepts one ROOT file per read_root() call");
    }
    bind_data.total_rows = binding.row_count;
    return_names = binding.schema.names;
    return_types = binding.schema.types;
    bind_data.SelectHistogramMode(std::move(binding), std::move(histogram));
    return true;
}

} // namespace duckdb::rootlake::direct
