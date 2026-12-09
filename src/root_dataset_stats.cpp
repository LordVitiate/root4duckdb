#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/core/root_registration.hpp"
#include "root4duckdb/core/root_text.hpp"
#include "root4duckdb/dataset/root_dataset_catalog.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include "duckdb/common/identifier.hpp"
#include "duckdb/main/connection.hpp"

#include <atomic>

namespace duckdb::rootlake
{

namespace
{

unique_ptr<FunctionData> DatasetStatsBind(
    ClientContext& context,
    TableFunctionBindInput& input,
    vector<LogicalType>& return_types,
    vector<Identifier>& return_names);
unique_ptr<GlobalTableFunctionState> DatasetStatsInit(ClientContext&, TableFunctionInitInput&);
void DatasetStatsScan(ClientContext&, TableFunctionInput& input, DataChunk& output);

} // namespace

void RegisterRootDatasetStats(ExtensionLoader& loader)
{
    TableFunction root_dataset_stats(
        "root_dataset_stats",
        {LogicalType::VARCHAR, LogicalType::VARCHAR},
        DatasetStatsScan,
        DatasetStatsBind,
        DatasetStatsInit);
    root_dataset_stats.GetSignature().WithTypedKwargs(
        "options",
        [](TypedKwargs& options)
        {
            ConfigureRootDatasetCatalogOptions(options);
        });
    loader.RegisterFunction(root_dataset_stats);
}

namespace
{

struct DatasetStatsBindData final : public TableFunctionData
{
    unique_ptr<FunctionData> Copy() const override
    {
        return make_uniq<DatasetStatsBindData>(*this);
    }
    bool Equals(const FunctionData&) const override
    {
        return false;
    }
    bool SupportStatementCache() const override
    {
        return false;
    }
    uint64_t row_count = 0;
    uint64_t non_null_count = 0;
    uint64_t null_count = 0;
    uint64_t nan_count = 0;
    uint64_t pos_inf_count = 0;
    uint64_t neg_inf_count = 0;
    uint64_t basket_count = 0;
    uint64_t compressed_bytes = 0;
    Value min_value;
    Value max_value;
    std::string snapshot_id;
};

struct DatasetStatsGlobalState final : public GlobalTableFunctionState
{
    std::atomic<bool> emitted{false};
    idx_t MaxThreads() const override
    {
        return 1;
    }
};

unique_ptr<FunctionData> DatasetStatsBind(ClientContext& context, TableFunctionBindInput& input,
                                                 vector<LogicalType>& return_types, vector<Identifier>& return_names)
{
    const auto catalog_path = input.inputs[0].ToString();
    const auto logical_path = NormalizePath(input.inputs[1].ToString());
    const RootDatasetCatalog catalog(context, catalog_path, input.named_parameters);
    const auto& sources = catalog.Sources();
    const auto physical_snapshot = catalog.PathSnapshot(logical_path);
    const auto schemas = sources.pinned_iceberg ? catalog.LoadSchemas(logical_path).schemas
                                               : std::vector<SchemaBinding>{};
    const auto files_relation = CatalogIndexRelationSQL(sources, "files", schemas, physical_snapshot);
    const auto schemas_relation = CatalogRelationSQL(sources.schemas, sources.sql_tables);
    const auto baskets_relation = CatalogIndexRelationSQL(sources, "baskets", schemas, physical_snapshot);
    std::string snapshot_files;
    std::string snapshot_baskets;
    if (!sources.snapshot_id.empty())
    {
        snapshot_files = " AND f.snapshot_id=" + SqlLiteral(physical_snapshot);
        snapshot_baskets = " AND b.snapshot_id=" + SqlLiteral(physical_snapshot);
    }
    const auto sql = "WITH cols AS (SELECT DISTINCT column_id FROM " + schemas_relation +
                     " WHERE logical_path=" + SqlLiteral(logical_path) +
                     "), f AS (SELECT "
                     "COALESCE(sum(value_count),0)::UBIGINT row_count, "
                     "COALESCE(sum(value_count-null_count),0)::UBIGINT non_null_count, "
                     "COALESCE(sum(null_count),0)::UBIGINT null_count, "
                     "COALESCE(sum(nan_count),0)::UBIGINT nan_count, "
                     "COALESCE(sum(pos_inf_count),0)::UBIGINT pos_inf_count, "
                     "COALESCE(sum(neg_inf_count),0)::UBIGINT neg_inf_count, "
                     "min(min_value)::DOUBLE min_value, max(max_value)::DOUBLE max_value "
                     "FROM " +
                     files_relation + " f JOIN cols USING(column_id) WHERE true" + snapshot_files +
                     "), b AS (SELECT COALESCE(count(*),0)::UBIGINT basket_count, "
                     "COALESCE(sum(compressed_size),0)::UBIGINT compressed_bytes FROM " +
                     baskets_relation + " b JOIN cols USING(column_id) WHERE true" + snapshot_baskets +
                     ") SELECT f.*, b.* FROM f CROSS JOIN b";
    Connection connection(*context.db);
    auto result = connection.Query(sql);
    EnsureQueryOK(*result, "compute ROOT dataset metadata statistics");
    auto bind = make_uniq<DatasetStatsBindData>();
    auto chunk = result->Fetch();
    if (!chunk || chunk->size() != 1)
    {
        throw IOException("ROOT dataset statistics query returned no row");
    }
    bind->row_count = chunk->GetValue(0, 0).GetValue<uint64_t>();
    bind->non_null_count = chunk->GetValue(1, 0).GetValue<uint64_t>();
    bind->null_count = chunk->GetValue(2, 0).GetValue<uint64_t>();
    bind->nan_count = chunk->GetValue(3, 0).GetValue<uint64_t>();
    bind->pos_inf_count = chunk->GetValue(4, 0).GetValue<uint64_t>();
    bind->neg_inf_count = chunk->GetValue(5, 0).GetValue<uint64_t>();
    bind->min_value = chunk->GetValue(6, 0);
    bind->max_value = chunk->GetValue(7, 0);
    bind->basket_count = chunk->GetValue(8, 0).GetValue<uint64_t>();
    bind->compressed_bytes = chunk->GetValue(9, 0).GetValue<uint64_t>();
    bind->snapshot_id = physical_snapshot;
    return_names = {"row_count", "non_null_count", "null_count",   "nan_count",        "pos_inf_count", "neg_inf_count",
                    "min_value", "max_value",      "basket_count", "compressed_bytes", "snapshot_id"};
    return_types = {LogicalType::UBIGINT, LogicalType::UBIGINT, LogicalType::UBIGINT, LogicalType::UBIGINT,
                    LogicalType::UBIGINT, LogicalType::UBIGINT, LogicalType::DOUBLE,  LogicalType::DOUBLE,
                    LogicalType::UBIGINT, LogicalType::UBIGINT, LogicalType::VARCHAR};
    return bind;
}

unique_ptr<GlobalTableFunctionState> DatasetStatsInit(ClientContext&, TableFunctionInitInput&)
{
    return make_uniq<DatasetStatsGlobalState>();
}

void DatasetStatsScan(ClientContext&, TableFunctionInput& input, DataChunk& output)
{
    auto& global = input.global_state->Cast<DatasetStatsGlobalState>();
    if (global.emitted.exchange(true))
    {
        output.SetCardinalityUnsafe(0);
        return;
    }
    const auto& bind = input.bind_data->Cast<DatasetStatsBindData>();
    output.data[0].SetValue(0, Value::UBIGINT(bind.row_count));
    output.data[1].SetValue(0, Value::UBIGINT(bind.non_null_count));
    output.data[2].SetValue(0, Value::UBIGINT(bind.null_count));
    output.data[3].SetValue(0, Value::UBIGINT(bind.nan_count));
    output.data[4].SetValue(0, Value::UBIGINT(bind.pos_inf_count));
    output.data[5].SetValue(0, Value::UBIGINT(bind.neg_inf_count));
    output.data[6].SetValue(0, bind.min_value);
    output.data[7].SetValue(0, bind.max_value);
    output.data[8].SetValue(0, Value::UBIGINT(bind.basket_count));
    output.data[9].SetValue(0, Value::UBIGINT(bind.compressed_bytes));
    output.data[10].SetValue(0, Value(bind.snapshot_id));
    output.SetCardinalityUnsafe(1);
}

} // namespace

} // namespace duckdb::rootlake
