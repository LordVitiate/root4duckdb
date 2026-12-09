#include "root4duckdb/direct/root_browse_bind_strategy.hpp"
#include "root4duckdb/direct/root_file_inspect_context.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"

#include "duckdb/common/exception.hpp"

#include <set>

namespace duckdb::rootlake::direct
{

bool RootBrowseBindStrategy::TryBind(RootFileInspectContext& context, RootScanBindData& bind_data,
                                     RootScanSchemaBuilder&, std::vector<std::string>& return_names,
                                     std::vector<LogicalType>& return_types) const
{
    if (context.HasRequestedPath())
    {
        return false;
    }
    std::set<std::string> children;
    std::vector<rootlake::RootPathChild> objects;
    rootlake::DescribePhysicalPath(context.File(), "/", objects);
    for (const auto& object : objects)
    {
        if (object.kind != "TREE")
        {
            children.insert(object.path);
            continue;
        }
        std::vector<rootlake::RootPathChild> branches;
        rootlake::DescribePhysicalPath(context.File(), object.path, branches);
        if (branches.empty())
        {
            children.insert(object.path);
        }
        for (const auto& branch : branches)
        {
            children.insert(branch.path);
        }
    }
    if (children.empty())
    {
        throw IOException("No readable ROOT objects were found in file");
    }
    bind_data.SelectBrowseMode(std::vector<std::string>(children.begin(), children.end()));
    return_names.emplace_back("path");
    return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
    return true;
}

} // namespace duckdb::rootlake::direct
