#include "root4duckdb/direct/root_scan_binder.hpp"
#include "root4duckdb/core/root_registration.hpp"
#include "root4duckdb/direct/root_scan_executor.hpp"
#include "root4duckdb/direct/root_scan_explain.hpp"
#include "root4duckdb/direct/root_scan_pruning.hpp"
#include "root4duckdb/direct/root_scan_state_factory.hpp"
#include "root4duckdb/core/root_scan_contract.hpp"
#include "duckdb/common/identifier.hpp"
#include "duckdb/main/profiler/profiling_node.hpp"

namespace duckdb
{

namespace
{
unique_ptr<FunctionData> ReadRootBind(ClientContext& context, TableFunctionBindInput& input,
                                      vector<LogicalType>& return_types, vector<Identifier>& return_names);

unique_ptr<GlobalTableFunctionState> ReadRootInit(ClientContext& context, TableFunctionInitInput& input);

unique_ptr<LocalTableFunctionState> ReadRootInitLocal(ExecutionContext&, TableFunctionInitInput& input,
                                                      GlobalTableFunctionState* global_state);

void ReadRootScan(ClientContext& context, TableFunctionInput& input, DataChunk& output);

InsertionOrderPreservingMap<string> ReadRootToString(TableFunctionToStringInput& input);

void ReadRootGetMetrics(TableFunctionGetMetricsInput& input);

double ReadRootProgress(ClientContext&, const FunctionData*, const GlobalTableFunctionState* state);
} // namespace

void RegisterReadRoot(ExtensionLoader& loader)
{
    TableFunction read_root(
        "read_root",
        {LogicalType::VARCHAR},
        ReadRootScan,
        ReadRootBind,
        ReadRootInit);
    read_root.GetSignature().WithTypedKwargs("options",
                                             [](TypedKwargs& options)
                                             {
                                                 options.Add("dictionary", LogicalType::VARCHAR);
                                                 options.Add("path_prefix", LogicalType::VARCHAR);
                                                 options.Add("reader_mode", LogicalType::VARCHAR);
                                                 options.Add("raw_validation_entries", LogicalType::UINTEGER);
                                                 options.Add("raw_max_entry_bytes", LogicalType::UBIGINT);
                                                 options.Add("raw_max_values_per_entry", LogicalType::UBIGINT);
                                                 options.Add("tree_cache_bytes", LogicalType::UBIGINT);
                                                 options.Add("entry_selection", LogicalType::VARCHAR);
                                                 options.Add("entry_selection_file", LogicalType::VARCHAR);
                                             });
    rootlake::ConfigureRootRelationScan(read_root);
    read_root.pushdown_complex_filter = rootlake::direct::RootScanCollectPruningHints;
    read_root.init_local = ReadRootInitLocal;
    read_root.to_string = ReadRootToString;
    read_root.get_metrics = ReadRootGetMetrics;
    read_root.table_scan_progress = ReadRootProgress;
    loader.RegisterFunction(read_root);
}

namespace
{
unique_ptr<FunctionData> ReadRootBind(ClientContext& context, TableFunctionBindInput& input,
                                      vector<LogicalType>& return_types, vector<Identifier>& return_names)
{
    vector<string> names;
    auto result = rootlake::direct::RootScanBinder().Bind(context, input, return_types, names);
    return_names = StringsToIdentifiers(names);
    return result;
}

unique_ptr<GlobalTableFunctionState> ReadRootInit(ClientContext& context, TableFunctionInitInput& input)
{
    return rootlake::direct::RootScanStateFactory().CreateGlobal(context, input);
}

unique_ptr<LocalTableFunctionState> ReadRootInitLocal(ExecutionContext&, TableFunctionInitInput& input,
                                                      GlobalTableFunctionState* global_state)
{
    return rootlake::direct::RootScanStateFactory().CreateLocal(input, global_state);
}

void ReadRootScan(ClientContext& context, TableFunctionInput& input, DataChunk& output)
{
    rootlake::direct::RootScanExecutor::Execute(context, input, output);
}

InsertionOrderPreservingMap<string> ReadRootToString(TableFunctionToStringInput& input)
{
    return rootlake::direct::RootScanExplain().Bound(input);
}

double ReadRootProgress(ClientContext&, const FunctionData*, const GlobalTableFunctionState* state)
{
    return rootlake::direct::RootScanExecutor::Progress(state);
}

void ReadRootGetMetrics(TableFunctionGetMetricsInput& input)
{
    const auto details = rootlake::direct::RootScanExplain().Running(input);
    for (const auto& item : details)
    {
        input.operator_metrics.AddExtraInfo(item.first, item.second);
    }
}
} // namespace

} // namespace duckdb
