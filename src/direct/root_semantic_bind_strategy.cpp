#include "root4duckdb/direct/root_semantic_bind_strategy.hpp"
#include "root4duckdb/direct/root_file_inspect_context.hpp"
#include "root4duckdb/direct/root_scan_schema_builder.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_headers.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_offset_types.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include "duckdb/common/exception.hpp"

#include <algorithm>

namespace duckdb::rootlake::direct
{

bool RootSemanticBindStrategy::TryBind(RootFileInspectContext& context, RootScanBindData& bind_data,
                                       RootScanSchemaBuilder& schema_builder,
                                       std::vector<std::string>& return_names,
                                       std::vector<LogicalType>& return_types) const
{
    if (!context.HasRequestedPath() || context.Path().Empty())
    {
        return false;
    }
    const auto path = context.Path().Canonical();
    rootlake::ParsedPath parsed;
    parsed.root_class = std::string(context.Path().RootClass());
    parsed.fields = context.Path().Fields();
    if (parsed.root_class.empty())
    {
        return false;
    }
    const auto root_object = context.RootObject();
    const bool root_object_is_tree = root_object && dynamic_cast<TTree*>(&root_object->get());
    if (!parsed.fields.empty() && !context.DictionaryLoaded() && !root_object_is_tree)
    {
        throw InvalidInputException("Semantic ROOT path '" + path +
                                    "' requires dictionary := '/path/to/libDictionary.so'. Binding complex classes "
                                    "from embedded StreamerInfo without a runtime dictionary is disabled because ROOT "
                                    "may construct unsafe emulated classes.");
    }
    auto* root_class = TClass::GetClass(parsed.root_class.c_str());
    if (!root_class || !root_class->HasDictionary())
    {
        return false;
    }
    auto* tree = rootlake::FindTree(context.File(), "", parsed.root_class);
    if (!tree)
    {
        return false;
    }
    auto* branch = rootlake::FindObjectBranch(*tree, parsed.root_class);
    if (!branch)
    {
        return false;
    }
    rootlake::SemanticPathSelection selection;
    if (!rootlake::SelectSemanticPath(root_class, parsed, path, selection))
    {
        return false;
    }
    bind_data.tree_name = tree->GetName();
    bind_data.total_rows = static_cast<uint64_t>(std::max<Long64_t>(0, tree->GetEntries()));
    if (!selection.primitive_paths.empty())
    {
        schema_builder.BindDirectPrimitives(bind_data, context.File(), selection.bind_prefix, selection.primitive_paths,
                                            return_names, return_types);
        if (bind_data.columns.size() > 1)
        {
            return true;
        }
        bind_data.columns.clear();
        return_names.clear();
        return_types.clear();
        return false;
    }
    if (!selection.child_paths.empty())
    {
        throw InvalidInputException("read_root relation '" + path +
                                    "' has no immediate primitive/string columns; use root_describe(...) to inspect "
                                    "the next logical level");
    }
    throw InvalidInputException(
        "read_root relation '" + path + "' exposes no readable immediate primitive/string columns");
}

} // namespace duckdb::rootlake::direct
