#include "root4duckdb/direct/root_physical_bind_strategy.hpp"
#include "root4duckdb/direct/root_file_inspect_context.hpp"
#include "root4duckdb/direct/root_scan_schema_builder.hpp"
#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include "duckdb/common/exception.hpp"

#include <algorithm>

namespace duckdb::rootlake::direct
{

bool RootPhysicalBindStrategy::TryBind(RootFileInspectContext& context, RootScanBindData& bind_data,
                                       RootScanSchemaBuilder& schema_builder,
                                       std::vector<std::string>& return_names,
                                       std::vector<LogicalType>& return_types) const
{
    if (!context.HasRequestedPath() || context.Path().Empty())
    {
        return false;
    }
    auto& file = context.File();
    const auto root_class = std::string(context.Path().RootClass());
    std::string physical_tree_path;
    std::vector<std::string> physical_fields;
    auto* physical_tree = rootlake::FindPhysicalPathTree(file, context.Path().Canonical(), physical_tree_path,
                                                         physical_fields);
    if (!physical_tree || rootlake::HasSemanticObjectTreePath(file, root_class))
    {
        const auto default_tree = context.DefaultTree();
        if (!default_tree)
        {
            return false;
        }
        const auto target = context.Path().ObjectKey();
        for (const auto& branch : CollectPrimitiveBranches(default_tree->get()))
        {
            if (branch.name == target)
            {
                throw InvalidInputException(
                    "read_root path_prefix must select a TTree/object/collection, "
                    "not primitive branch '" +
                    branch.name + "'; select path_prefix := '/" + default_tree->get().GetName() +
                    "' and project the '" + branch.name + "' SQL column instead");
            }
        }
        return false;
    }
    const auto prefix = context.Path().Canonical();
    std::vector<rootlake::RootPathChild> children;
    rootlake::DescribePhysicalPath(file, prefix, children);
    std::vector<std::string> primitive_paths;
    for (const auto& child : children)
    {
        if ((child.is_string || child.is_primitive) && !child.is_fixed_array && !child.is_container &&
            rootlake::PrimitiveTypeSize(child.root_type))
        {
            primitive_paths.push_back(child.path);
        }
    }
    if (primitive_paths.empty() && !context.Path().Fields().empty())
    {
        const auto resolved = rootlake::ResolveRootPath(file, prefix);
        if (!resolved.levels.empty() && (resolved.levels.back().is_primitive || resolved.levels.back().is_string))
        {
            auto terminal = resolved.levels.back();
            const bool synthetic_value = resolved.path.fields.size() < physical_fields.size();
            if (synthetic_value)
            {
                terminal.name = "value";
                terminal.is_container = false;
                terminal.is_fixed_array = false;
            }
            auto* branch = resolved.physical_branch;
            const bool independent_branch = !synthetic_value && branch && physical_tree->GetEntries() == 0 &&
                                            branch->GetEntries() > 0 && branch->GetMother() == branch &&
                                            !dynamic_cast<TBranchElement*>(branch);
            if (!independent_branch)
            {
                rootlake::RequireRelationTarget(terminal, prefix);
            }
            primitive_paths.push_back(prefix);
        }
    }
    if (primitive_paths.empty())
    {
        throw InvalidInputException("ROOT physical relation has no readable primitive fields: " + prefix);
    }
    bind_data.tree_name = physical_tree_path;
    bind_data.total_rows = static_cast<uint64_t>(std::max<Long64_t>(0, physical_tree->GetEntries()));
    schema_builder.BindDirectPrimitives(bind_data, file, primitive_paths.front() == prefix ? prefix : prefix + "/",
                                        primitive_paths, return_names, return_types);
    std::vector<TBranch*> scalar_branches;
    bool needs_primitive_mode = false;
    bool scalar_relation = bind_data.columns.size() > 1;
    for (auto& column : bind_data.columns)
    {
        if (column.name == "entry_id" && column.levels.empty())
        {
            continue;
        }
        if (column.levels.size() != 1 || column.is_virtual_index || column.levels.back().is_fixed_array)
        {
            scalar_relation = false;
            break;
        }
        const auto resolved = rootlake::ResolveRootPath(file, column.logical_path);
        auto* branch = resolved.physical_branch;
        auto* leaf = branch ? branch->GetLeaf(branch->GetName()) : nullptr;
        if (!leaf || dynamic_cast<TBranchElement*>(branch) || leaf->GetLeafCount() ||
            (!column.is_string && leaf->GetLenStatic() != 1))
        {
            scalar_relation = false;
            break;
        }
        column.primitive_branch_name = branch->GetName();
        scalar_branches.push_back(branch);
        needs_primitive_mode = needs_primitive_mode || column.is_string ||
                               branch->GetEntries() != physical_tree->GetEntries();
    }
    if (scalar_relation)
    {
        bind_data.total_rows = rootlake::PhysicalScalarBranchEntries(scalar_branches);
        if (needs_primitive_mode)
        {
            bind_data.SelectPrimitiveTreeMode();
        }
    }
    else
    {
        for (auto& column : bind_data.columns)
        {
            column.primitive_branch_name.clear();
            if (column.is_string)
            {
                throw InvalidInputException("ROOT physical TLeafC requires a scalar branch relation: " + prefix);
            }
        }
    }
    return bind_data.columns.size() > 1;
}

std::vector<RootPrimitiveBranch> RootPhysicalBindStrategy::CollectPrimitiveBranches(TTree& tree) const
{
    std::vector<RootPrimitiveBranch> result;
    auto* branches = tree.GetListOfBranches();
    for (int index = 0; branches && index < branches->GetEntries(); ++index)
    {
        auto* branch = dynamic_cast<TBranch*>(branches->At(index));
        if (!branch || dynamic_cast<TBranchElement*>(branch))
        {
            continue;
        }
        TLeaf* leaf = branch->GetLeaf(branch->GetName());
        if (leaf)
        {
            result.push_back({branch->GetName(), leaf->GetTypeName(), branch, leaf});
        }
    }
    return result;
}

} // namespace duckdb::rootlake::direct
