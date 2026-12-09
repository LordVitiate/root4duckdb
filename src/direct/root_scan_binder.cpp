#include "root4duckdb/direct/root_scan_binder.hpp"
#include "root4duckdb/core/root_missing_dictionary_scope.hpp"
#include "root4duckdb/direct/root_browse_bind_strategy.hpp"
#include "root4duckdb/direct/root_file_inspect_context.hpp"
#include "root4duckdb/direct/root_histogram_bind_strategy.hpp"
#include "root4duckdb/direct/root_missing_bind_strategy.hpp"
#include "root4duckdb/direct/root_physical_bind_strategy.hpp"
#include "root4duckdb/direct/root_scan_schema_builder.hpp"
#include "root4duckdb/direct/root_semantic_bind_strategy.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_dictionary.hpp"
#include "root4duckdb/core/root_input_resolver.hpp"
#include "root4duckdb/serialized/root_reader_mode.hpp"

#include "duckdb/common/exception.hpp"

#include <algorithm>

namespace duckdb::rootlake::direct
{

unique_ptr<FunctionData> RootScanBinder::Bind(ClientContext& context, TableFunctionBindInput& input,
                                              vector<LogicalType>& return_types, vector<string>& return_names) const
{
    rootlake::RootMissingDictionaryScope dictionary_diagnostics;
    const RootDebugOperationScope debug_operation("RootScanBind");
    auto bind_data = make_uniq<RootScanBindData>();
    ConfigureOptions(*bind_data, context, input);
    const bool dictionary_loaded = LoadRequestedDictionary(context, input);
    bind_data->root_access.dictionary_cleanup_mode = rootlake::RootDictionaryCleanupMode::FULL;

    const auto path_parameter = input.named_parameters.find("path_prefix");
    const bool has_requested_path = path_parameter != input.named_parameters.end();
    const std::string requested_path = has_requested_path ? path_parameter->second.ToString() : std::string();
    RootFileInspectContext inspect_context(*bind_data, has_requested_path, requested_path, dictionary_loaded);
    RootScanSchemaBuilder schema_builder;
    RootBrowseBindStrategy browse;
    RootHistogramBindStrategy histogram;
    RootPhysicalBindStrategy physical;
    RootSemanticBindStrategy semantic;
    RootMissingBindStrategy missing;
    const IRootBindStrategy* strategies[] = {&browse, &histogram, &physical, &semantic, &missing};

    for (const auto* strategy : strategies)
    {
        if (!strategy->TryBind(inspect_context, *bind_data, schema_builder, return_names, return_types))
        {
            continue;
        }
        if (bind_data->entry_selection_active && !bind_data->IsSemanticMode() && !bind_data->IsPrimitiveTreeMode() &&
            !bind_data->IsEmptyMode())
        {
            throw InvalidInputException("entry_selection requires a ROOT tree relation");
        }
        schema_builder.AddMultiFileIdentityColumns(*bind_data, return_names, return_types);
        return bind_data;
    }
    throw InternalException("ROOT bind strategy pipeline produced no result");
}

void RootScanBinder::ConfigureOptions(RootScanBindData& bind_data, ClientContext& context,
                                      TableFunctionBindInput& input) const
{
    bind_data.input_specification = input.inputs[0].ToString();
    bind_data.root_paths = rootlake::RootInputResolver(context).Resolve(bind_data.input_specification);
    bind_data.root_path = bind_data.root_paths.front();
    ParseEntrySelectionOptions(input, bind_data.entry_selection, bind_data.entry_selection_active);
    for (const auto& selected : bind_data.entry_selection)
    {
        if (std::find(bind_data.root_paths.begin(), bind_data.root_paths.end(), selected.first) ==
            bind_data.root_paths.end())
        {
            throw InvalidInputException("entry_selection source is not in ROOT input: " + selected.first);
        }
    }
    auto reader_mode = input.named_parameters.find("reader_mode");
    if (reader_mode != input.named_parameters.end())
    {
        bind_data.root_access.reader_mode = rootlake::ParseRootReaderMode(reader_mode->second.ToString());
    }
    auto raw_validation = input.named_parameters.find("raw_validation_entries");
    if (raw_validation != input.named_parameters.end())
    {
        bind_data.root_access.validation_entries = raw_validation->second.GetValue<uint32_t>();
    }
    auto raw_entry_limit = input.named_parameters.find("raw_max_entry_bytes");
    if (raw_entry_limit != input.named_parameters.end())
    {
        bind_data.root_access.max_entry_bytes = raw_entry_limit->second.GetValue<uint64_t>();
    }
    auto raw_value_limit = input.named_parameters.find("raw_max_values_per_entry");
    if (raw_value_limit != input.named_parameters.end())
    {
        bind_data.root_access.max_values_per_entry = raw_value_limit->second.GetValue<uint64_t>();
    }
    auto tree_cache = input.named_parameters.find("tree_cache_bytes");
    if (tree_cache != input.named_parameters.end())
    {
        bind_data.root_access.tree_cache_bytes = tree_cache->second.GetValue<uint64_t>();
    }
    bind_data.root_access.Validate();
    RootDebug("BIND.BEGIN", "root_input=" + bind_data.input_specification +
                                " resolved_files=" + std::to_string(bind_data.root_paths.size()) +
                                " inputs=" + std::to_string(input.inputs.size()) +
                                " named_parameters=" + std::to_string(input.named_parameters.size()));
}

bool RootScanBinder::LoadRequestedDictionary(ClientContext& context, TableFunctionBindInput& input) const
{
    auto dictionary = input.named_parameters.find("dictionary");
    if (dictionary == input.named_parameters.end())
    {
        RootDebug("DICT.NONE", "dictionary parameter was not supplied");
        return false;
    }
    const std::string path = dictionary->second.ToString();
    if (path.empty())
    {
        RootDebug("DICT.EMPTY", "dictionary parameter is empty");
        return false;
    }
    return rootlake::LoadRootDictionary(context, path);
}

} // namespace duckdb::rootlake::direct
