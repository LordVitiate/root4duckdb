#include "root4duckdb/core/root_scan_contract.hpp"
#include "root4duckdb/core/root_registration.hpp"
#include "root4duckdb/dataset/root_dataset_catalog.hpp"
#include "root4duckdb/dataset/root_dataset_scan_binder.hpp"
#include "root4duckdb/dataset/root_dataset_scan_executor.hpp"
#include "root4duckdb/dataset/root_structural_filter.hpp"
#include "root4duckdb/dataset/root_dataset_scan_explain.hpp"
#include "root4duckdb/dataset/root_dataset_scan_state_factory.hpp"

#include "duckdb/common/identifier.hpp"
#include "duckdb/main/profiler/profiling_node.hpp"

namespace duckdb::rootlake
{

namespace
{

unique_ptr<FunctionData> ReadRootDatasetBind(
    ClientContext& context,
    TableFunctionBindInput& input,
    vector<LogicalType>& return_types,
    vector<Identifier>& return_names);
unique_ptr<GlobalTableFunctionState> ReadRootDatasetInit(ClientContext& context, TableFunctionInitInput& input);
unique_ptr<LocalTableFunctionState> ReadRootDatasetInitLocal(
    ExecutionContext&,
    TableFunctionInitInput&,
    GlobalTableFunctionState*);
void ReadRootDatasetScan(ClientContext& context, TableFunctionInput& input, DataChunk& output);
InsertionOrderPreservingMap<string> ReadRootDatasetToString(TableFunctionToStringInput& input);
void ReadRootDatasetGetMetrics(TableFunctionGetMetricsInput& input);
double ReadRootDatasetProgress(ClientContext&, const FunctionData*, const GlobalTableFunctionState* state);
unique_ptr<NodeStatistics> ReadRootDatasetCardinality(ClientContext&, const FunctionData* bind_data);
virtual_column_map_t DatasetVirtualColumns(ClientContext&, optional_ptr<FunctionData>);

} // namespace

void RegisterReadRootDataset(ExtensionLoader& loader)
{
    TableFunction read_root_dataset(
        "read_root_dataset",
        {LogicalType::VARCHAR, LogicalType::VARCHAR},
        ReadRootDatasetScan,
        ReadRootDatasetBind,
        ReadRootDatasetInit,
        ReadRootDatasetInitLocal);
    read_root_dataset.GetSignature().WithTypedKwargs(
        "options",
        [](TypedKwargs& options)
        {
            options.Add("dictionary", LogicalType::VARCHAR);
            options.Add("dictionary_cleanup", LogicalType::VARCHAR);
            ConfigureRootDatasetCatalogOptions(options);
            options.Add("path_predicates", LogicalType::VARCHAR);
            options.Add("tree_cache_bytes", LogicalType::UBIGINT);
            options.Add("reader_mode", LogicalType::VARCHAR);
            options.Add("raw_validation_entries", LogicalType::UINTEGER);
            options.Add("raw_max_entry_bytes", LogicalType::UBIGINT);
            options.Add("raw_max_values_per_entry", LogicalType::UBIGINT);
            options.Add("coalesce_gap_bytes", LogicalType::UBIGINT);
            options.Add("require_fresh_index", LogicalType::BOOLEAN);
            options.Add("max_open_files", LogicalType::UINTEGER);
            options.Add("memory_budget_bytes", LogicalType::UBIGINT);
            options.Add("estimated_reader_bytes", LogicalType::UBIGINT);
            options.Add("entry_selection", LogicalType::VARCHAR);
            options.Add("entry_selection_file", LogicalType::VARCHAR);
            options.Add("row_limit", LogicalType::UBIGINT);
        });
    ConfigureRootRelationScan(read_root_dataset);
    read_root_dataset.pushdown_complex_filter = CollectRootDatasetStructuralFilters;
    read_root_dataset.to_string = ReadRootDatasetToString;
    read_root_dataset.get_metrics = ReadRootDatasetGetMetrics;
    read_root_dataset.table_scan_progress = ReadRootDatasetProgress;
    read_root_dataset.cardinality = ReadRootDatasetCardinality;
    read_root_dataset.get_virtual_columns = DatasetVirtualColumns;
    loader.RegisterFunction(read_root_dataset);
}

namespace
{

virtual_column_map_t DatasetVirtualColumns(ClientContext&, optional_ptr<FunctionData>)
{
    virtual_column_map_t columns;
    columns.emplace(COLUMN_IDENTIFIER_EMPTY, TableColumn("", LogicalType::BOOLEAN));
    return columns;
}

unique_ptr<FunctionData> ReadRootDatasetBind(ClientContext& context, TableFunctionBindInput& input,
                                             vector<LogicalType>& return_types, vector<Identifier>& return_names)
{
    vector<string> names;
    auto result = DatasetScanBinder().Bind(context, input, return_types, names);
    return_names = StringsToIdentifiers(names);
    return result;
}

unique_ptr<GlobalTableFunctionState> ReadRootDatasetInit(ClientContext& context, TableFunctionInitInput& input)
{
    return DatasetScanStateFactory().CreateGlobal(context, input);
}

unique_ptr<LocalTableFunctionState> ReadRootDatasetInitLocal(ExecutionContext&, TableFunctionInitInput&,
                                                             GlobalTableFunctionState*)
{
    return DatasetScanStateFactory().CreateLocal();
}

void ReadRootDatasetScan(ClientContext& context, TableFunctionInput& input, DataChunk& output)
{
    DatasetScanExecutor::Scan(context, input, output);
}

InsertionOrderPreservingMap<string> ReadRootDatasetToString(TableFunctionToStringInput& input)
{
    return DatasetScanExplain().Bound(input);
}

void ReadRootDatasetGetMetrics(TableFunctionGetMetricsInput& input)
{
    const auto details = DatasetScanExplain().Running(input);
    for (const auto& item : details)
    {
        input.operator_metrics.AddExtraInfo(item.first, item.second);
    }
}

double ReadRootDatasetProgress(ClientContext&, const FunctionData*, const GlobalTableFunctionState* state)
{
    return DatasetScanExecutor::Progress(state);
}

unique_ptr<NodeStatistics> ReadRootDatasetCardinality(ClientContext&, const FunctionData* bind_data)
{
    return DatasetScanStateFactory().Cardinality(bind_data);
}

} // namespace

} // namespace duckdb::rootlake
