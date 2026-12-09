#include <cstdlib>
#include <cstring>

#include "root4duckdb/index/root_index_result_writer.hpp"
#include "root4duckdb/core/root_registration.hpp"
#include "root4duckdb/index/root_index_binder.hpp"
#include "root4duckdb/index/root_index_coordinator.hpp"
#include "duckdb/common/identifier.hpp"

namespace duckdb::rootlake
{

namespace
{
unique_ptr<FunctionData> RootBuildIndexBind(ClientContext&,
                                            TableFunctionBindInput& input,
                                            vector<LogicalType>& return_types,
                                            vector<Identifier>& return_names);

unique_ptr<GlobalTableFunctionState> RootBuildIndexInit(ClientContext&, TableFunctionInitInput&);

void RootBuildIndexScan(ClientContext& context, TableFunctionInput& input, DataChunk& output);

double RootBuildIndexProgress(ClientContext&, const FunctionData*, const GlobalTableFunctionState* state);
} // namespace

void RegisterRootBuildIndex(ExtensionLoader& loader)
{
    TableFunction root_build_index(
        Identifier("root_build_index"),
        {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR},
        RootBuildIndexScan,
        RootBuildIndexBind,
        RootBuildIndexInit);
    root_build_index.GetSignature().WithTypedKwargs("options",
                                                    [](TypedKwargs& options)
                                                    {
                                                        options.Add("dictionary", LogicalType::VARCHAR);
                                                        options.Add("dictionary_cleanup", LogicalType::VARCHAR);
                                                        options.Add("reader_mode", LogicalType::VARCHAR);
                                                        options.Add("raw_validation_entries", LogicalType::UINTEGER);
                                                        options.Add("raw_max_entry_bytes", LogicalType::UBIGINT);
                                                        options.Add("raw_max_values_per_entry", LogicalType::UBIGINT);
                                                        options.Add("tree_cache_bytes", LogicalType::UBIGINT);
                                                        options.Add("bloom_bytes", LogicalType::UINTEGER);
                                                        options.Add("bloom_false_positive_rate", LogicalType::DOUBLE);
                                                        options.Add("index_threads", LogicalType::UINTEGER);
                                                        options.Add("max_in_flight_files", LogicalType::UINTEGER);
                                                        options.Add("memory_budget_bytes", LogicalType::UBIGINT);
                                                        options.Add("estimated_worker_bytes", LogicalType::UBIGINT);
                                                        options.Add("metadata_flush_bytes", LogicalType::UBIGINT);
                                                        options.Add("chunk_id", LogicalType::VARCHAR);
                                                        options.Add("manifest_fingerprint", LogicalType::VARCHAR);
                                                        options.Add("dictionary_fingerprint", LogicalType::VARCHAR);
                                                        options.Add("overwrite", LogicalType::BOOLEAN);
                                                        options.Add("allow_partial", LogicalType::BOOLEAN);
                                                        options.Add("resume", LogicalType::BOOLEAN);
                                                        options.Add("update_mode", LogicalType::VARCHAR);
                                                        options.Add("allow_source_removal", LogicalType::BOOLEAN);
                                                        options.Add("dry_run", LogicalType::BOOLEAN);
                                                        options.Add("catalog_mode", LogicalType::VARCHAR);
                                                    });
    root_build_index.table_scan_progress = RootBuildIndexProgress;
    loader.RegisterFunction(root_build_index);
}

namespace
{
unique_ptr<FunctionData> RootBuildIndexBind(ClientContext&,
                                            TableFunctionBindInput& input,
                                            vector<LogicalType>& return_types,
                                            vector<Identifier>& return_names)
{
    vector<string> names;
    auto result = RootIndexBinder().Bind(input, return_types, names);
    return_names = StringsToIdentifiers(names);
    return result;
}

unique_ptr<GlobalTableFunctionState> RootBuildIndexInit(ClientContext&, TableFunctionInitInput&)
{
    auto state = make_uniq<BuildIndexGlobalState>();
    const auto* mode = std::getenv("ROOT4DUCKDB_INDEX_PROGRESS");
    state->log_progress = mode && std::strcmp(mode, "log") == 0;
    return state;
}

void RootBuildIndexScan(ClientContext& context, TableFunctionInput& input, DataChunk& output)
{
    auto& state = input.global_state->Cast<BuildIndexGlobalState>();
    if (!state.built)
    {
        RootIndexCoordinator().Run(context, input);
        state.built = true;
    }
    RootIndexResultWriter().Write(input, output);
}

double RootBuildIndexProgress(ClientContext&, const FunctionData*, const GlobalTableFunctionState* state)
{
    return state ? static_cast<const BuildIndexGlobalState*>(state)->Progress() : 0.0;
}
} // namespace

} // namespace duckdb::rootlake
