#include "root4duckdb/direct/root_missing_bind_strategy.hpp"
#include "root4duckdb/direct/root_file_inspect_context.hpp"
#include "root4duckdb/direct/root_scan_schema_builder.hpp"

#include "duckdb/common/exception.hpp"

namespace duckdb::rootlake::direct
{

bool RootMissingBindStrategy::TryBind(RootFileInspectContext& context, RootScanBindData& bind_data,
                                      RootScanSchemaBuilder& schema_builder,
                                      std::vector<std::string>& return_names,
                                      std::vector<LogicalType>& return_types) const
{
    if (!context.HasRequestedPath())
    {
        return false;
    }
    if (!context.DefaultTree().has_value())
    {
        throw IOException("No TTree found in ROOT file and requested path is not a supported ROOT analysis object.");
    }
    schema_builder.BindEmptyResult(bind_data, context.Path().Canonical(), return_names, return_types);
    return true;
}

} // namespace duckdb::rootlake::direct
