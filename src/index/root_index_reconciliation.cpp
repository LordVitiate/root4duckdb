#include "root4duckdb/index/root_index_reconciliation.hpp"
#include "root4duckdb/index/root_index_builder.hpp"
#include "root4duckdb/index/root_index_schema.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/core/root_text.hpp"
#include "root4duckdb/iceberg/root_iceberg_catalog.hpp"

#include "duckdb/main/appender.hpp"
#include "duckdb/main/connection.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace duckdb::rootlake
{
namespace fs = std::filesystem;
namespace
{

void Run(Connection& connection, const std::string& sql, const std::string& label)
{
    auto result = connection.Query(sql);
    EnsureQueryOK(*result, label);
}

void AddCount(uint64_t& value, uint64_t increment)
{
    if (increment > std::numeric_limits<uint64_t>::max() - value)
    {
        throw IOException("ROOT generation counter overflow");
    }
    value += increment;
}

void WritePart(Connection& connection, const fs::path& path, const std::string& table, const std::string& select)
{
    const auto typed = "SELECT " + RootIndexParquetProjection(table) + " FROM (" + select + ")";
    if (fs::is_regular_file(path))
    {
        const auto saved = "SELECT * FROM read_parquet(" + SqlLiteral(path.string()) + ")";
        auto check = connection.Query("SELECT NOT EXISTS ((" + typed + ") EXCEPT ALL (" + saved +
                                      ")) AND NOT EXISTS ((" + saved + ") EXCEPT ALL (" + typed + "))");
        EnsureQueryOK(*check, "validate resumed generation membership");
        if (!check->Fetch()->GetValue(0, 0).GetValue<bool>())
        {
            throw IOException("ROOT generation membership changed during recovery");
        }
        return;
    }
    const auto pending = path.string() + ".pending";
    fs::remove(pending);
    Run(connection, "COPY (" + typed + ") TO " + SqlLiteral(pending) +
                    " (FORMAT PARQUET, COMPRESSION ZSTD, " + RootIndexFieldIdsSQL(table) + ")",
        "write ROOT generation membership");
    fs::rename(pending, path);
}

} // namespace

RootIndexReconciliation::RootIndexReconciliation(ClientContext& context, const BuildIndexBindData& bind,
                                                 const std::vector<std::string>& files, std::string contract)
    : tree(bind.tree_name), contract_id(std::move(contract)), mode(bind.update_mode), desired_paths(bind.logical_paths)
{
    std::map<std::string, std::vector<Fragment>> previous;
    std::set<std::string> previous_paths;
    if (bind.catalog_mode == "sqlite" && IsRootIcebergCatalog(bind.output_dir) &&
        RootIcebergTableExists(bind.output_dir, "commits"))
    {
        Connection connection(*context.db);
        auto latest = connection.Query("SELECT root_snapshot_id FROM " +
                                       RootIcebergRelation(bind.output_dir, "commits") +
                                       " WHERE state='COMMITTED' ORDER BY committed_at_ns DESC LIMIT 1");
        EnsureQueryOK(*latest, "resolve previous ROOT generation");
        if (latest->RowCount() == 1)
        {
            parent = latest->Fetch()->GetValue(0, 0).ToString();
        }
        if (!parent.empty() && mode != "replace")
        {
            auto pinned = connection.Query("SELECT iceberg_snapshot_id FROM " +
                                          RootIcebergRelation(bind.output_dir, "snapshots") +
                                          " WHERE root_snapshot_id=" + SqlLiteral(parent) +
                                          " AND table_name='generation_sources'");
            EnsureQueryOK(*pinned, "resolve previous ROOT generation membership");
            if (pinned->RowCount() != 1)
            {
                throw IOException("Previous generation has no source membership; "
                                  "build a new native catalog with update_mode=replace");
            }
            const auto id = pinned->Fetch()->GetValue(0, 0).GetValue<int64_t>();
            const auto relation = RootIcebergRelation(bind.output_dir, "generation_sources", id, {}, parent);
            auto rows = connection.Query("SELECT root_uri,tree_name,logical_path,column_id,"
                                         "file_id,physical_snapshot_id,"
                                         "schema_id,total_entries,event_base,value_count,"
                                         "basket_count,file_size,mtime_ns,"
                                         "source_device,source_inode,source_ctime_ns,"
                                         "identity_available,contract_id FROM " + relation);
            EnsureQueryOK(*rows, "read previous ROOT source fragments");
            for (const auto& row : *rows)
            {
                if (row.GetBaseValue(1).ToString() != tree)
                {
                    throw IOException("ROOT generation tree changed; use update_mode=replace");
                }
                Fragment fragment;
                fragment.path = row.GetBaseValue(2).ToString();
                fragment.column = row.GetBaseValue(3).ToString();
                fragment.file_id = row.GetBaseValue(4).ToString();
                fragment.origin = row.GetBaseValue(5).ToString();
                fragment.schema = row.GetBaseValue(6).ToString();
                fragment.entries = row.GetBaseValue(7).GetValue<uint64_t>();
                fragment.event_base = row.GetBaseValue(8).GetValue<uint64_t>();
                fragment.values = row.GetBaseValue(9).GetValue<uint64_t>();
                fragment.baskets = row.GetBaseValue(10).GetValue<uint64_t>();
                fragment.identity.size = row.GetBaseValue(11).GetValue<uint64_t>();
                fragment.identity.mtime_ns = row.GetBaseValue(12).GetValue<int64_t>();
                fragment.identity.device = std::stoull(row.GetBaseValue(13).ToString());
                fragment.identity.inode = std::stoull(row.GetBaseValue(14).ToString());
                fragment.identity.ctime_ns = row.GetBaseValue(15).GetValue<int64_t>();
                fragment.identity.available = row.GetBaseValue(16).GetValue<bool>();
                fragment.contract = row.GetBaseValue(17).ToString();
                auto& fragments = previous[row.GetBaseValue(0).ToString()];
                if (fragment.origin.empty() || fragment.file_id.empty() ||
                    std::any_of(fragments.begin(), fragments.end(),
                                 [&](const auto& old) { return old.path == fragment.path; }))
                {
                    throw IOException("Invalid or duplicate previous ROOT source fragment");
                }
                if (!fragments.empty() && (fragments.front().identity != fragment.identity ||
                    fragments.front().entries != fragment.entries ||
                    fragments.front().event_base != fragment.event_base ||
                    fragments.front().file_id != fragment.file_id))
                {
                    throw IOException("Conflicting previous ROOT source identity");
                }
                previous_paths.insert(fragment.path);
                fragments.push_back(std::move(fragment));
            }
            if (previous.empty())
            {
                throw IOException("Previous ROOT generation has no source membership");
            }
            for (const auto& [uri, fragments] : previous)
            {
                if (fragments.size() != previous_paths.size())
                {
                    throw IOException("Incomplete previous ROOT generation source coverage: " + uri);
                }
            }
        }
    }
    if (mode != "replace" && parent.empty())
    {
        throw InvalidInputException("Incremental ROOT indexing requires a committed native Iceberg generation");
    }
    if (mode == "extend" && bind.resume &&
        std::all_of(desired_paths.begin(), desired_paths.end(),
                    [&](const auto& path) { return previous_paths.count(path); }))
    {
        mode = "refresh";
        desired_paths.assign(previous_paths.begin(), previous_paths.end());
    }
    if (mode == "extend")
    {
        for (const auto& path : desired_paths)
        {
            if (previous_paths.count(path))
            {
                throw InvalidInputException("ROOT path is already indexed: " + path);
            }
        }
        desired_paths.insert(desired_paths.end(), previous_paths.begin(), previous_paths.end());
        std::sort(desired_paths.begin(), desired_paths.end());
    }
    const std::set<std::string> requested(files.begin(), files.end());
    if (requested.size() != files.size())
    {
        throw InvalidInputException("Duplicate ROOT source in inventory");
    }
    if (mode != "replace")
    {
        for (const auto& [uri, fragments] : previous)
        {
            (void)fragments;
            if (!requested.count(uri))
            {
                if (mode != "refresh" || !bind.allow_source_removal)
                {
                    throw InvalidInputException("ROOT source omitted from inventory: " + uri +
                                                "; explicit allow_source_removal required");
                }
                removed.push_back(uri);
            }
        }
    }
    same_inventory = mode == "refresh" && previous.size() == files.size() &&
                     previous_paths == std::set<std::string>(desired_paths.begin(), desired_paths.end());
    sources.reserve(files.size());
    for (const auto& uri : files)
    {
        Source source;
        source.uri = uri;
        source.identity = ReadRootSourceIdentity(uri);
        const auto found = previous.find(uri);
        for (const auto& path : desired_paths)
        {
            const Fragment* match = nullptr;
            if (source.identity.available && found != previous.end())
            {
                for (const auto& fragment : found->second)
                {
                    if (fragment.path == path && fragment.identity == source.identity &&
                        fragment.contract == contract_id)
                    {
                        match = &fragment;
                        break;
                    }
                }
            }
            if (match)
            {
                source.reused.push_back(*match);
            }
            else
            {
                source.missing.push_back(path);
            }
        }
        if (mode == "extend" && source.reused.size() != previous_paths.size())
        {
            throw IOException("ROOT source or index contract changed during extension: " + uri + "; use refresh");
        }
        same_inventory = same_inventory && source.missing.empty();
        sources.push_back(std::move(source));
    }
}

RootIndexFilePlan RootIndexReconciliation::Inspect(const RootIndexBuildOptions& options, idx_t index) const
{
    const auto& source = sources.at(index);
    RootIndexFilePlan plan;
    if (source.missing.empty())
    {
        plan.path = source.uri;
        plan.identity = source.identity;
        plan.entries = source.reused.front().entries;
    }
    else
    {
        auto subset = options;
        subset.logical_paths = source.missing;
        plan = InspectRootIndexFile(subset, source.uri);
    }
    plan.paths_to_index = source.missing;
    if (plan.error.empty() && (ReadRootSourceIdentity(source.uri) != source.identity ||
        plan.identity != source.identity ||
        (!source.reused.empty() && plan.entries != source.reused.front().entries)))
    {
        plan.error = "ROOT source changed during reconciliation: " + source.uri;
    }
    return plan;
}

void RootIndexReconciliation::MarkReused(const std::vector<RootIndexFilePlan>& plans,
                                         BuildIndexGlobalState& state) const
{
    for (idx_t i = 0; i < plans.size(); ++i)
    {
        if (!plans[i].error.empty() || !plans[i].paths_to_index.empty())
        {
            continue;
        }
        const auto& fragments = sources.at(i).reused;
        auto& status = state.statuses.at(i);
        status.file_path = plans[i].path;
        status.file_id = fragments.front().file_id;
        status.entries = plans[i].entries;
        status.status = "OK";
        status.message = "reused ROOT index fragments";
        for (const auto& fragment : fragments)
        {
            AddCount(status.flattened_values, fragment.values);
            AddCount(status.baskets, fragment.baskets);
            if (!status.schema_id.empty()) status.schema_id += ',';
            status.schema_id += fragment.schema;
        }
    }
}

void RootIndexReconciliation::CompleteStatuses(const std::vector<RootIndexFilePlan>& plans,
                                               BuildIndexGlobalState& state) const
{
    for (idx_t i = 0; i < plans.size(); ++i)
    {
        auto& status = state.statuses.at(i);
        const auto& reused = sources.at(i).reused;
        if (status.status != "OK" || plans[i].paths_to_index.empty() || reused.empty())
        {
            continue;
        }
        if (status.file_id != reused.front().file_id)
        {
            throw IOException("ROOT source identity differs between reused and new fragments");
        }
        for (const auto& fragment : reused)
        {
            AddCount(status.flattened_values, fragment.values);
            AddCount(status.baskets, fragment.baskets);
            if (!status.schema_id.empty()) status.schema_id += ',';
            status.schema_id += fragment.schema;
        }
        status.message += "; reused " + std::to_string(reused.size()) + " paths";
    }
}

const std::string& RootIndexReconciliation::Parent() const
{
    return parent;
}

bool RootIndexReconciliation::IsNoop(const std::vector<RootIndexFilePlan>& plans) const
{
    if (!same_inventory)
    {
        return false;
    }
    for (idx_t i = 0; i < plans.size(); ++i)
    {
        if (!plans[i].error.empty() || plans[i].event_base != sources.at(i).reused.front().event_base)
        {
            return false;
        }
    }
    return true;
}

void RootIndexReconciliation::DescribeDryRun(const std::vector<RootIndexFilePlan>& plans,
                                             BuildIndexGlobalState& state) const
{
    MarkReused(plans, state);
    for (idx_t i = 0; i < plans.size(); ++i)
    {
        if (!plans[i].error.empty()) continue;
        auto& status = state.statuses.at(i);
        status.file_path = plans[i].path;
        status.entries = plans[i].entries;
        status.status = plans[i].paths_to_index.empty() ? "REUSE" : "INDEX";
        if (!plans[i].paths_to_index.empty())
        {
            status.message = "index " + JoinStrings(plans[i].paths_to_index, ",") +
                             "; reuse " + std::to_string(sources.at(i).reused.size()) + " paths";
        }
    }
    for (const auto& uri : removed)
    {
        RootIndexBuildStatus status;
        status.file_path = uri;
        status.status = "REMOVE";
        status.message = "exclude source from new generation; original file retained";
        state.statuses.push_back(std::move(status));
    }
}

void RootIndexReconciliation::Write(ClientContext& context, const fs::path& staging, const std::string& dataset_id,
                                    const std::vector<RootIndexFilePlan>& plans,
                                    const BuildIndexGlobalState& state) const
{
    Connection connection(*context.db);
    Run(connection, "CREATE TEMP TABLE generation_members (" + RootIndexColumnDefinitions("generation_sources") + ")",
        "create ROOT generation membership");
    Run(connection, "CREATE TEMP TABLE generation_inventory (root_uri VARCHAR, event_base UBIGINT, "
                    "total_entries UBIGINT, "
                    "file_size UBIGINT, mtime_ns BIGINT, source_device VARCHAR, source_inode VARCHAR, "
                    "source_ctime_ns BIGINT, identity_available BOOLEAN)", "create ROOT generation inventory");
    Appender inventory(connection, "generation_inventory");
    Appender members(connection, "generation_members");
    uint64_t expected = 0;
    bool new_fragments = false;
    for (idx_t i = 0; i < plans.size(); ++i)
    {
        if (state.statuses.at(i).status != "OK")
        {
            continue;
        }
        const auto& plan = plans[i];
        const auto& id = plan.identity;
        AddCount(expected, desired_paths.size());
        new_fragments |= !plan.paths_to_index.empty();
        inventory.AppendRow(Value(plan.path), plan.event_base, plan.entries, id.size, id.mtime_ns,
                            Value(std::to_string(id.device)), Value(std::to_string(id.inode)),
                            id.ctime_ns, id.available);
        for (const auto& fragment : sources.at(i).reused)
        {
            members.AppendRow(Value(state.snapshot_id), Value(dataset_id), Value(plan.path), Value(tree),
                              Value(fragment.path), Value(fragment.column), Value(fragment.file_id),
                              Value(fragment.origin),
                              plan.event_base, plan.entries, id.size, id.mtime_ns, Value(std::to_string(id.device)),
                              Value(std::to_string(id.inode)), id.ctime_ns, id.available, Value(fragment.schema),
                              fragment.values, fragment.baskets, Value(contract_id));
        }
    }
    inventory.Close();
    members.Close();
    if (new_fragments)
    {
        const auto parts = staging / "parts" / "*" / "segment-*" / "root_files.parquet";
        const auto files = "read_parquet(" + SqlLiteral(parts.string()) + ")";
        const auto schemas = "read_parquet(" + SqlLiteral((staging / "root_schemas.parquet").string()) + ")";
        Run(connection, "INSERT INTO generation_members SELECT " + SqlLiteral(state.snapshot_id) + "," +
                        SqlLiteral(dataset_id) + ",f.root_uri,f.tree_name,s.logical_path,"
                        "f.column_id,f.file_id,f.snapshot_id,"
                        "i.event_base,i.total_entries,i.file_size,i.mtime_ns,"
                        "i.source_device,i.source_inode,i.source_ctime_ns,"
                        "i.identity_available,f.schema_id,f.value_count,f.basket_count," + SqlLiteral(contract_id) +
                        " FROM " + files + " f JOIN (SELECT DISTINCT schema_id,column_id,logical_path FROM " + schemas +
                        ") s USING(schema_id,column_id) JOIN generation_inventory i USING(root_uri)"
                        " WHERE f.snapshot_id=" + SqlLiteral(state.snapshot_id) + " AND f.total_entries=i.total_entries"
                        " AND f.event_base=i.event_base AND f.file_size=i.file_size AND f.mtime_ns=i.mtime_ns"
                        " AND f.tree_name=" + SqlLiteral(tree), "assemble new ROOT source membership");
    }
    auto check = connection.Query("SELECT count(*), count(DISTINCT (root_uri,logical_path)), "
                                  "count(DISTINCT (file_id,column_id)) FROM generation_members");
    EnsureQueryOK(*check, "validate ROOT generation coverage");
    auto counts = check->Fetch();
    if (expected == 0 || counts->GetValue(0, 0).GetValue<uint64_t>() != expected ||
        counts->GetValue(1, 0).GetValue<uint64_t>() != expected ||
        counts->GetValue(2, 0).GetValue<uint64_t>() != expected)
    {
        throw IOException("Incomplete or duplicate ROOT generation source coverage");
    }
    WritePart(connection, staging / "root_generation_sources.parquet", "generation_sources",
              "SELECT * FROM generation_members");
    WritePart(connection, staging / "root_path_sources.parquet", "path_sources",
              "SELECT DISTINCT snapshot_id AS root_snapshot_id,logical_path,physical_snapshot_id," +
              SqlLiteral(parent) + " AS parent_root_snapshot_id FROM generation_members");
}

} // namespace duckdb::rootlake
