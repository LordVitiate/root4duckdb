#include "root4duckdb/iceberg/root_iceberg_catalog.hpp"
#include "root4duckdb/iceberg/root_iceberg_internal.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/index/root_index_build_lock.hpp"
#include "duckdb/main/connection.hpp"

#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/function/table_function.hpp"

#include "iceberg/manifest/manifest_entry.h"
#include "iceberg/table.h"
#include "iceberg/table_scan.h"
#include "iceberg/update/expire_snapshots.h"

#include <filesystem>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duckdb::rootlake
{

namespace fs = std::filesystem;

namespace
{

using iceberg::Namespace;
using iceberg::TableIdentifier;
using iceberg_internal::OpenCatalog;
using iceberg_internal::SqlCatalog;
using iceberg_internal::SqlLiteral;
using iceberg_internal::Take;

std::unordered_map<std::string, RootIcebergTableCommit> ReadStateFromCatalog(
    const std::shared_ptr<SqlCatalog>& catalog);
unique_ptr<FunctionData> CatalogInspectBind(
    ClientContext&,
    TableFunctionBindInput& input,
    vector<LogicalType>& types,
    vector<Identifier>& names);
unique_ptr<GlobalTableFunctionState> CatalogInspectInit(ClientContext&, TableFunctionInitInput&);
void CatalogInspectScan(ClientContext&, TableFunctionInput& input, DataChunk& output);

struct ExpireBindData final : public TableFunctionData
{
    std::string catalog, table;
    int64_t older_than;
    int32_t retain_last;
    bool dry_run;
};

struct ExpireState final : public GlobalTableFunctionState
{
    int64_t candidates = 0;
    bool applied = false;
    bool done = false;
};

unique_ptr<FunctionData> ExpireBind(ClientContext&, TableFunctionBindInput& input,
                                   vector<LogicalType>& types, vector<Identifier>& names)
{
    auto data = make_uniq<ExpireBindData>();
    data->catalog = input.inputs[0].ToString();
    data->table = input.inputs[1].ToString();
    data->older_than = input.inputs[2].GetValue<int64_t>();
    data->retain_last = input.inputs[3].GetValue<int32_t>();
    data->dry_run = input.inputs[4].GetValue<bool>();
    const std::set<std::string> supported{"files", "schemas", "access", "baskets",
                                          "generation_sources", "path_sources"};
    if (!supported.count(data->table) || data->older_than <= 0 || data->retain_last <= 0)
    {
        throw InvalidInputException("Expected an Iceberg index table, positive epoch milliseconds "
                                    "and retain_last >= 1");
    }
    names = {"candidate_snapshots", "applied"};
    types = {LogicalType::BIGINT, LogicalType::BOOLEAN};
    return data;
}

unique_ptr<GlobalTableFunctionState> ExpireInit(ClientContext& context, TableFunctionInitInput& input)
{
    const auto& bind = input.bind_data->Cast<ExpireBindData>();
    if (!IsRootIcebergCatalog(bind.catalog))
    {
        throw IOException("Not a native ROOT Iceberg catalog: " + bind.catalog);
    }
    RootIndexBuildLock lock(fs::path(bind.catalog));
    Connection connection(*context.db);
    auto pins = connection.Query("SELECT DISTINCT iceberg_snapshot_id FROM " +
        RootIcebergRelation(bind.catalog, "snapshots") + " WHERE table_name=" + SqlLiteral(bind.table) +
        " AND root_snapshot_id IN (SELECT root_snapshot_id FROM " + RootIcebergRelation(bind.catalog, "commits") +
        " WHERE state='COMMITTED')");
    EnsureQueryOK(*pins, "resolve protected ROOT generations");
    std::set<int64_t> protected_ids;
    for (const auto& row : *pins)
    {
        protected_ids.insert(row.GetBaseValue(0).GetValue<int64_t>());
    }
    auto catalog = OpenCatalog(bind.catalog);
    auto table = Take(catalog->LoadTable(TableIdentifier{Namespace{{"root_index"}}, bind.table}), "load Iceberg table");
    auto expire = Take(table->NewExpireSnapshots(), "create snapshot expiration");
    expire->ExpireOlderThan(bind.older_than).RetainLast(bind.retain_last).CleanupLevel(iceberg::CleanupLevel::kNone);
    auto plan = Take(expire->Apply(), "plan snapshot expiration");
    for (const auto id : plan.snapshot_ids_to_remove)
    {
        if (protected_ids.count(id))
        {
            throw IOException("Snapshot expiration would invalidate a committed ROOT generation");
        }
    }
    for (const auto& name : plan.refs_to_remove)
    {
        if (name.rfind("root4duckdb-generation-", 0) == 0)
        {
            throw IOException("Snapshot expiration would remove a protected ROOT generation tag");
        }
    }
    auto state = make_uniq<ExpireState>();
    state->candidates = static_cast<int64_t>(plan.snapshot_ids_to_remove.size());
    if (!bind.dry_run && state->candidates != 0)
    {
        iceberg_internal::Ensure(expire->Commit(), "commit snapshot expiration without file cleanup");
        state->applied = true;
    }
    return state;
}

void ExpireScan(ClientContext&, TableFunctionInput& input, DataChunk& output)
{
    auto& state = input.global_state->Cast<ExpireState>();
    if (state.done)
    {
        return;
    }
    output.data[0].SetValue(0, Value::BIGINT(state.candidates));
    output.data[1].SetValue(0, Value::BOOLEAN(state.applied));
    output.SetCardinalityUnsafe(1);
    state.done = true;
}

} // namespace

void RegisterRootIcebergCatalog(ExtensionLoader& loader)
{
    const TableFunction function("root_iceberg_catalog", {LogicalType::VARCHAR}, CatalogInspectScan, CatalogInspectBind,
                                 CatalogInspectInit);
    loader.RegisterFunction(function);
    iceberg_internal::RegisterRootIcebergMetadataScan(loader);
    loader.RegisterFunction(TableFunction("root_iceberg_expire_snapshots",
        {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::BIGINT, LogicalType::INTEGER, LogicalType::BOOLEAN},
        ExpireScan, ExpireBind, ExpireInit));
}

bool IsRootIcebergCatalog(const std::string& catalog_root)
{
    std::error_code error;
    return fs::is_regular_file(fs::path(catalog_root) / "catalog.sqlite", error) && !error;
}

std::unordered_map<std::string, RootIcebergTableCommit> LoadRootIcebergCatalogState(const std::string& catalog_root)
{
    if (!IsRootIcebergCatalog(catalog_root))
    {
        throw IOException("Not a ROOT4DuckDB Iceberg SqlCatalog: " + catalog_root);
    }
    return ReadStateFromCatalog(OpenCatalog(catalog_root));
}

bool RootIcebergTableExists(const std::string& catalog_root, const std::string& table_name)
{
    auto catalog = OpenCatalog(catalog_root);
    return Take(catalog->TableExists(TableIdentifier{Namespace{{"root_index"}}, table_name}),
                "check Iceberg metadata table " + table_name);
}

std::string RootIcebergRelation(const std::string& catalog_root, const std::string& table_name,
                                int64_t iceberg_snapshot_id, const std::vector<std::string>& column_ids,
                                const std::string& physical_snapshot,
                                const std::vector<std::string>& physical_snapshots)
{
    std::string columns;
    for (const auto& id : column_ids)
    {
        if (!columns.empty()) columns += ',';
        columns += SqlLiteral(id);
    }
    std::string origins;
    for (const auto& id : physical_snapshots)
    {
        if (!origins.empty()) origins += ',';
        origins += SqlLiteral(id);
    }
    if (!physical_snapshot.empty())
    {
        if (!origins.empty())
        {
            throw InvalidInputException("Conflicting ROOT Iceberg generation filters");
        }
        origins = SqlLiteral(physical_snapshot);
    }
    const auto relation = "root_iceberg_metadata_scan(" + SqlLiteral(catalog_root) + "," +
                          SqlLiteral(table_name) + "," + std::to_string(iceberg_snapshot_id) + "::BIGINT,[" +
                          columns + "]::VARCHAR[],[" + origins + "]::VARCHAR[])";
    std::string residual;
    if (!columns.empty())
    {
        residual = "column_id IN (" + columns + ")";
    }
    if (!origins.empty())
    {
        if (!residual.empty()) residual += " AND ";
        residual += "snapshot_id IN (" + origins + ")";
    }
    return residual.empty() ? relation : "(SELECT * FROM " + relation + " WHERE " + residual + ")";
}

std::string RootIcebergCommittedSnapshotsRelation(const std::string& catalog_root, uint32_t index_version)
{
    const auto commits = RootIcebergRelation(catalog_root, "commits");
    return "(SELECT root_snapshot_id AS snapshot_id, root_snapshot_id, state, " + std::to_string(index_version) +
           "::INTEGER AS index_version, committed_at_ns AS created_at_ns, "
           "committed_at_ns, manifest_fingerprint, dictionary_fingerprint FROM " +
           commits + ")";
}

namespace
{

std::unordered_map<std::string, RootIcebergTableCommit> ReadStateFromCatalog(const std::shared_ptr<SqlCatalog>& catalog)
{
    std::unordered_map<std::string, RootIcebergTableCommit> out;
    for (const auto& name : {"files", "schemas", "access", "baskets",
                             "generation_sources", "path_sources", "snapshots", "commits"})
    {
        const TableIdentifier identifier{Namespace{{"root_index"}}, name};
        const auto exists = Take(catalog->TableExists(identifier), "check Iceberg table " + identifier.ToString());
        if (!exists)
        {
            continue;
        }
        auto table = Take(catalog->LoadTable(identifier), "load Iceberg table " + identifier.ToString());
        RootIcebergTableCommit state;
        state.table_name = name;
        state.metadata_location = std::string(table->metadata_file_location());
        auto snapshot_result = table->current_snapshot();
        if (snapshot_result && snapshot_result.value())
        {
            state.iceberg_snapshot_id = snapshot_result.value()->snapshot_id;
            state.manifest_list = snapshot_result.value()->manifest_list;
        }
        out.try_emplace(name, std::move(state));
    }
    return out;
}

struct CatalogInspectBindData final : public TableFunctionData
{
    std::vector<RootIcebergTableCommit> rows;
};

struct CatalogInspectState final : public GlobalTableFunctionState
{
    idx_t offset = 0;
    idx_t MaxThreads() const override
    {
        return 1;
    }
};

unique_ptr<FunctionData> CatalogInspectBind(ClientContext&, TableFunctionBindInput& input, vector<LogicalType>& types,
                                            vector<Identifier>& names)
{
    auto data = make_uniq<CatalogInspectBindData>();
    auto state = LoadRootIcebergCatalogState(input.inputs[0].ToString());
    for (const auto& name : {"files", "schemas", "access", "baskets",
                             "generation_sources", "path_sources", "snapshots", "commits"})
    {
        auto it = state.find(name);
        if (it != state.end())
        {
            data->rows.push_back(it->second);
        }
    }
    names = {"table_name", "iceberg_snapshot_id", "metadata_location", "manifest_list"};
    types = {LogicalType::VARCHAR, LogicalType::BIGINT, LogicalType::VARCHAR, LogicalType::VARCHAR};
    return data;
}

unique_ptr<GlobalTableFunctionState> CatalogInspectInit(ClientContext&, TableFunctionInitInput&)
{
    return make_uniq<CatalogInspectState>();
}

void CatalogInspectScan(ClientContext&, TableFunctionInput& input, DataChunk& output)
{
    auto& bind = input.bind_data->Cast<CatalogInspectBindData>();
    auto& state = input.global_state->Cast<CatalogInspectState>();
    idx_t count = 0;
    while (state.offset < bind.rows.size() && count < STANDARD_VECTOR_SIZE)
    {
        const auto& row = bind.rows[state.offset++];
        output.data[0].SetValue(count, Value(row.table_name));
        output.data[1].SetValue(count, Value::BIGINT(row.iceberg_snapshot_id));
        output.data[2].SetValue(count, Value(row.metadata_location));
        output.data[3].SetValue(count, Value(row.manifest_list));
        ++count;
    }
    output.SetCardinalityUnsafe(count);
}

} // namespace

} // namespace duckdb::rootlake
