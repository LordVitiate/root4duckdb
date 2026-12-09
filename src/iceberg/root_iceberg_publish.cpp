#include "root4duckdb/iceberg/root_iceberg_internal.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/iceberg/root_iceberg_partition.hpp"
#include "root4duckdb/index/root_index_pipeline_utils.hpp"
#include "root4duckdb/index/root_index_schema.hpp"

#include "duckdb/common/string_util.hpp"
#include "duckdb/main/connection.hpp"

#include "iceberg/manifest/manifest_entry.h"
#include "iceberg/partition_spec.h"
#include "iceberg/schema.h"
#include "iceberg/schema_field.h"
#include "iceberg/sort_order.h"
#include "iceberg/snapshot.h"
#include "iceberg/table.h"
#include "iceberg/table_metadata.h"
#include "iceberg/table_scan.h"
#include "iceberg/type.h"
#include "iceberg/update/fast_append.h"
#include "iceberg/update/snapshot_manager.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <memory>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duckdb::rootlake
{
namespace fs = std::filesystem;

namespace
{

using iceberg::DataFile;
using iceberg::FileFormatType;
using iceberg::Namespace;
using iceberg::PartitionSpec;
using iceberg::Schema;
using iceberg::SchemaField;
using iceberg::SortOrder;
using iceberg::Table;
using iceberg::TableIdentifier;
using iceberg::Type;
using iceberg_internal::AbsolutePath;
using iceberg_internal::Ensure;
using iceberg_internal::EnsureDirectory;
using iceberg_internal::FileUri;
using iceberg_internal::OpenCatalog;
using iceberg_internal::SqlCatalog;
using iceberg_internal::SqlLiteral;
using iceberg_internal::Take;

std::shared_ptr<Type> IndexTypeToIceberg(const std::string& type)
{
    if (type == "BOOLEAN") return std::make_shared<iceberg::BooleanType>();
    if (type == "BIGINT") return std::make_shared<iceberg::LongType>();
    if (type == "DOUBLE") return std::make_shared<iceberg::DoubleType>();
    if (type == "BLOB") return std::make_shared<iceberg::BinaryType>();
    if (type == "VARCHAR") return std::make_shared<iceberg::StringType>();
    throw InvalidInputException("Unsupported ROOT index physical type: " + type);
}

struct IndexSchema
{
    std::shared_ptr<Schema> schema;
    std::string name_mapping_json;
};

IndexSchema MakeIndexSchema(const std::string& table)
{
    std::vector<SchemaField> fields;
    nlohmann::json mapping = nlohmann::json::array();
    for (const auto& field : RootIndexFields(table))
    {
        fields.push_back(SchemaField::MakeOptional(field.id, field.name, IndexTypeToIceberg(field.PhysicalType())));
        mapping.push_back({{"field-id", field.id}, {"names", nlohmann::json::array({field.name})}});
    }
    auto schema = Take(Schema::Make(std::move(fields), Schema::kInitialSchemaId, std::vector<int32_t>{}),
                       "build ROOT index Iceberg schema");
    return {std::shared_ptr<Schema>(std::move(schema)), mapping.dump()};
}

void ValidateIndexParquet(ClientContext& context, const std::string& table, const std::string& path)
{
    Connection connection(*context.db);
    auto result = connection.Query("SELECT name, field_id, duckdb_type FROM parquet_schema(" + SqlLiteral(path) +
                                   ") WHERE type IS NOT NULL");
    if (result->HasError())
    {
        throw IOException("Read ROOT index Parquet schema: " + result->GetError());
    }
    const auto& expected = RootIndexFields(table);
    if (result->RowCount() != expected.size())
    {
        throw IOException("ROOT index Parquet column count mismatch: " + path);
    }
    size_t index = 0;
    for (const auto& row : *result)
    {
        const auto& field = expected.at(index++);
        const auto id = row.GetBaseValue(1);
        if (row.GetBaseValue(0).ToString() != field.name || id.IsNull() ||
            id.GetValue<int64_t>() != field.id || row.GetBaseValue(2).ToString() != field.PhysicalType())
        {
            throw IOException("ROOT index Parquet field contract mismatch: " + path + ": " + field.name);
        }
    }
}

std::vector<std::string> ListCommittedParts(const fs::path& staging, const std::string& filename)
{
    std::vector<std::string> result;
    const auto parts = staging / "parts";
    if (!fs::is_directory(parts))
    {
        return result;
    }
    for (const auto& worker : fs::directory_iterator(parts))
    {
        if (!worker.is_directory() || worker.is_symlink())
        {
            continue;
        }
        for (const auto& segment : fs::directory_iterator(worker.path()))
        {
            const auto name = segment.path().filename().string();
            if (!segment.is_directory() || segment.is_symlink() || name.rfind("segment-", 0) != 0)
            {
                continue;
            }
            const auto parquet = segment.path() / filename;
            if (fs::is_regular_file(parquet))
            {
                result.push_back(parquet.string());
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

uint64_t ParquetRowCount(ClientContext& context, const std::string& parquet_path)
{
    Connection connection(*context.db);
    auto result = connection.Query("SELECT count(*) FROM read_parquet(" + SqlLiteral(parquet_path) + ")");
    if (result->HasError())
    {
        throw IOException("count Parquet metadata part: " + result->GetError());
    }
    auto chunk = result->Fetch();
    if (!chunk || chunk->size() != 1)
    {
        throw IOException("Parquet row count query returned no row: " + parquet_path);
    }
    return chunk->GetValue(0, 0).GetValue<uint64_t>();
}

void PopulateFileMetrics(ClientContext& context, const std::string& table, const std::string& path, DataFile& file)
{
    Connection connection(*context.db);
    auto result = connection.Query("SELECT path_in_schema, sum(num_values)::BIGINT, "
                                   "sum(total_compressed_size)::BIGINT, "
                                   "CASE WHEN count(stats_null_count)=count(*) THEN sum(stats_null_count)::BIGINT END "
                                   "FROM parquet_metadata(" + SqlLiteral(path) + ") GROUP BY path_in_schema");
    if (result->HasError())
    {
        throw IOException("Read ROOT index Parquet metrics: " + result->GetError());
    }
    const auto& fields = RootIndexFields(table);
    for (const auto& row : *result)
    {
        const auto name = row.GetBaseValue(0).ToString();
        const auto field = std::find_if(fields.begin(), fields.end(),
                                        [&](const auto& entry) { return entry.name == name; });
        if (field == fields.end())
        {
            throw IOException("Unexpected ROOT index Parquet metrics column: " + name);
        }
        const auto values = row.GetBaseValue(1).GetValue<int64_t>();
        const auto bytes = row.GetBaseValue(2).GetValue<int64_t>();
        if (values != file.record_count || bytes < 0)
        {
            throw IOException("Invalid ROOT index Parquet metrics: " + name);
        }
        file.value_counts.emplace(field->id, values);
        file.column_sizes.emplace(field->id, bytes);
        const auto nulls = row.GetBaseValue(3);
        if (!nulls.IsNull())
        {
            const auto count = nulls.GetValue<int64_t>();
            if (count < 0 || count > values)
            {
                throw IOException("Invalid ROOT index Parquet null count: " + name);
            }
            file.null_value_counts.emplace(field->id, count);
        }
    }
    if (const auto* field = RootIndexPartitionField(table); field && file.record_count > 0)
    {
        const auto& values = file.partition.values();
        if (values.size() == 1 && !values.front().IsNull())
        {
            const auto bound = Take(values.front().Serialize(), "serialize ROOT index partition bound");
            file.lower_bounds.emplace(field->id, bound);
            file.upper_bounds.emplace(field->id, bound);
        }
    }
}

std::shared_ptr<Table> GetOrCreateTable(const std::shared_ptr<SqlCatalog>& catalog, const TableIdentifier& identifier,
                                        const IndexSchema& inferred, const std::string& table_location)
{
    const auto exists = Take(catalog->TableExists(identifier), "check Iceberg table " + identifier.ToString());
    if (exists)
    {
        auto table = Take(catalog->LoadTable(identifier), "load Iceberg table " + identifier.ToString());
        auto current_schema = Take(table->schema(), "load schema for " + identifier.ToString());
        if (table->metadata()->format_version != 2 ||
            !current_schema->SameSchema(*inferred.schema))
        {
            throw IOException("Iceberg schema mismatch for " + identifier.ToString() +
                              "; automatic unsafe schema replacement is forbidden");
        }
        return table;
    }
    const std::unordered_map<std::string, std::string> properties{
        {"write.format.default", "parquet"},
        {"schema.name-mapping.default", inferred.name_mapping_json},
        {"root4duckdb.catalog-format", "iceberg-sqlite-v1"},
    };
    static_assert(iceberg::TableMetadata::kDefaultTableFormatVersion == 2,
                  "Review native SqlCatalog creation when changing the default Iceberg format");
    auto table = Take(catalog->CreateTable(identifier, inferred.schema,
                                          MakeRootIndexPartitionSpec(identifier.name, *inferred.schema),
                                          SortOrder::Unsorted(), table_location, properties),
                      "create Iceberg table " + identifier.ToString());
    if (table->metadata()->format_version != 2 ||
        !Take(table->schema(), "verify created Iceberg schema")->SameSchema(*inferred.schema))
    {
        throw IOException("Unexpected Iceberg table format or schema: " + identifier.ToString());
    }
    return table;
}

void ProtectSnapshot(Table& table, const std::string& root_snapshot_id, int64_t snapshot_id)
{
    const auto tag = "root4duckdb-generation-" + root_snapshot_id;
    const auto& refs = table.metadata()->refs;
    const auto existing = refs.find(tag);
    if (existing == refs.end())
    {
        auto manager = Take(table.NewSnapshotManager(), "protect ROOT generation snapshot");
        manager->CreateTag(tag, snapshot_id);
        manager->SetMaxRefAgeMs(tag, std::numeric_limits<int64_t>::max());
        Ensure(manager->CheckErrors(), "validate ROOT generation tag");
        Ensure(manager->Commit(), "commit ROOT generation tag");
        Ensure(table.Refresh(), "refresh tagged Iceberg snapshot");
    }
    else if (existing->second->type() != iceberg::SnapshotRefType::kTag ||
             existing->second->snapshot_id != snapshot_id ||
             existing->second->max_ref_age_ms() != std::numeric_limits<int64_t>::max())
    {
        throw IOException("Conflicting Iceberg generation tag: " + tag);
    }
}

std::vector<RootIcebergTableCommit> ReuseParentTables(ClientContext& context,
                                                     const std::shared_ptr<SqlCatalog>& catalog,
                                                     const std::string& catalog_root, const fs::path& staging,
                                                     const std::string& generation)
{
    Connection connection(*context.db);
    auto parent_query = connection.Query("SELECT DISTINCT parent_root_snapshot_id FROM read_parquet(" +
                                         SqlLiteral((staging / "root_path_sources.parquet").string()) + ")");
    EnsureQueryOK(*parent_query, "resolve reused ROOT generation parent");
    if (parent_query->RowCount() != 1)
    {
        throw IOException("Missing or ambiguous reused ROOT generation parent");
    }
    const auto parent = parent_query->Fetch()->GetValue(0, 0).ToString();
    if (parent.empty())
    {
        throw IOException("Cannot publish empty ROOT fragments without a parent");
    }
    auto committed = connection.Query("SELECT count(*) FROM " + RootIcebergRelation(catalog_root, "commits") +
                                      " WHERE state='COMMITTED' AND root_snapshot_id=" + SqlLiteral(parent));
    EnsureQueryOK(*committed, "validate reused ROOT generation parent");
    if (committed->Fetch()->GetValue(0, 0).GetValue<uint64_t>() != 1)
    {
        throw IOException("Reused ROOT generation parent is not committed");
    }
    auto mapping = connection.Query("SELECT table_name,iceberg_snapshot_id,record_count FROM " +
                                    RootIcebergRelation(catalog_root, "snapshots") + " WHERE root_snapshot_id=" +
                                    SqlLiteral(parent) + " AND table_name IN ('files','schemas','access','baskets')");
    EnsureQueryOK(*mapping, "resolve reused Iceberg table snapshots");
    std::map<std::string, RootIcebergTableCommit> unique;
    for (const auto& row : *mapping)
    {
        RootIcebergTableCommit out;
        out.table_name = row.GetBaseValue(0).ToString();
        out.iceberg_snapshot_id = row.GetBaseValue(1).GetValue<int64_t>();
        out.record_count = row.GetBaseValue(2).GetValue<uint64_t>();
        auto table = Take(catalog->LoadTable(TableIdentifier{Namespace{{"root_index"}}, out.table_name}),
                          "load reused Iceberg metadata table");
        std::shared_ptr<iceberg::Snapshot> snapshot;
        for (const auto& candidate : table->snapshots())
        {
            if (candidate->snapshot_id == out.iceberg_snapshot_id)
            {
                snapshot = candidate;
                break;
            }
        }
        if (!snapshot)
        {
            throw IOException("Reused Iceberg snapshot no longer exists: " + out.table_name);
        }
        ProtectSnapshot(*table, generation, out.iceberg_snapshot_id);
        out.metadata_location = std::string(table->metadata_file_location());
        out.manifest_list = snapshot->manifest_list;
        if (!unique.emplace(out.table_name, out).second)
        {
            throw IOException("Duplicate reused Iceberg snapshot mapping: " + out.table_name);
        }
    }
    std::vector<RootIcebergTableCommit> result;
    for (const auto* name : {"files", "schemas", "access", "baskets"})
    {
        if (!unique.count(name))
        {
            throw IOException("Incomplete reused Iceberg snapshot mapping");
        }
        result.push_back(unique.at(name));
    }
    return result;
}

RootIcebergTableCommit AppendParquetFiles(ClientContext& context, const std::shared_ptr<SqlCatalog>& catalog,
                                          const std::string& catalog_root, const std::string& root_snapshot_id,
                                          const std::string& table_name,
                                          const std::vector<std::string>& input_parquets)
{
    if (input_parquets.empty())
    {
        throw IOException("Missing Parquet metadata parts for Iceberg table " + table_name);
    }
    for (const auto& source : input_parquets)
    {
        if (!fs::is_regular_file(source))
        {
            throw IOException("Missing Parquet metadata part for Iceberg table " + table_name + ": " + source);
        }
    }
    for (const auto& source : input_parquets)
    {
        ValidateIndexParquet(context, table_name, source);
    }
    const auto inferred = MakeIndexSchema(table_name);
    const TableIdentifier identifier{Namespace{{"root_index"}}, table_name};
    const auto table_path = fs::path(AbsolutePath(catalog_root)) / "warehouse" / "root_index" / table_name;
    EnsureDirectory(table_path / "metadata");
    const auto data_path = table_path / "data";
    EnsureDirectory(data_path);
    auto table = GetOrCreateTable(catalog, identifier, inferred, FileUri(table_path.string()));
    const auto spec = EnsureRootIndexPartitionSpec(table_name, *table);
    const auto parts = PrepareRootIndexPartitions(context, table_name, input_parquets);
    std::vector<std::string> source_parquets;
    source_parquets.reserve(parts.size());
    for (const auto& part : parts)
    {
        ValidateIndexParquet(context, table_name, part.path);
        source_parquets.push_back(part.path);
    }
    const std::string generation_key = "root4duckdb.generation-id";
    const auto find_generation = [&]() -> std::shared_ptr<iceberg::Snapshot>
    {
        std::shared_ptr<iceberg::Snapshot> found;
        for (const auto& snapshot : table->snapshots())
        {
            const auto marker = snapshot->summary.find(generation_key);
            if (marker == snapshot->summary.end() || marker->second != root_snapshot_id)
            {
                continue;
            }
            if (found)
            {
                throw IOException("Duplicate Iceberg generation snapshot: " + identifier.ToString());
            }
            found = snapshot;
        }
        return found;
    };
    const auto destination_for = [&](idx_t i)
    {
        const auto basename = fs::path(source_parquets.at(i)).filename().string();
        return data_path / (source_parquets.size() == 1
                                ? root_snapshot_id + "-" + basename
                                : root_snapshot_id + "-part-" + std::to_string(i) + "-" + basename);
    };
    const auto make_commit = [&](const std::shared_ptr<iceberg::Snapshot>& snapshot, uint64_t rows)
    {
        if (!snapshot)
        {
            throw IOException("Iceberg generation snapshot not found: " + identifier.ToString());
        }
        ProtectSnapshot(*table, root_snapshot_id, snapshot->snapshot_id);
        RootIcebergTableCommit out;
        out.table_name = table_name;
        out.iceberg_snapshot_id = snapshot->snapshot_id;
        out.metadata_location = std::string(table->metadata_file_location());
        out.manifest_list = snapshot->manifest_list;
        out.record_count = rows;
        return out;
    };

    if (const auto recovered = find_generation())
    {
        auto scan_builder = Take(table->NewScan(), "scan recovered Iceberg generation");
        scan_builder->UseSnapshot(recovered->snapshot_id);
        auto scan = Take(scan_builder->Build(), "build recovered Iceberg scan");
        std::unordered_map<std::string, idx_t> expected;
        for (idx_t i = 0; i < source_parquets.size(); ++i)
        {
            if (!expected.emplace(FileUri(destination_for(i).string()), i).second)
            {
                throw IOException("Duplicate expected Iceberg data file");
            }
        }
        const auto prefix = FileUri(data_path.string()) + "/" + root_snapshot_id + "-";
        uint64_t rows = 0;
        for (const auto& task : Take(scan->PlanFiles(), "plan recovered Iceberg generation"))
        {
            if (!task || !task->data_file())
            {
                throw IOException("Invalid recovered Iceberg data file");
            }
            const auto& file = *task->data_file();
            if (file.file_path.rfind(prefix, 0) != 0)
            {
                continue;
            }
            const auto found = expected.find(file.file_path);
            if (found == expected.end() || !task->delete_files().empty())
            {
                throw IOException("Unexpected data file in recovered Iceberg generation: " + file.file_path);
            }
            const auto destination = destination_for(found->second);
            if (file.partition_spec_id != spec->spec_id() || !(file.partition == parts.at(found->second).partition) ||
                file.record_count < 0 || file.file_size_in_bytes < 0 ||
                static_cast<uint64_t>(file.record_count) > std::numeric_limits<uint64_t>::max() - rows ||
                !fs::is_regular_file(destination) ||
                fs::file_size(destination) != static_cast<uint64_t>(file.file_size_in_bytes) ||
                ParquetRowCount(context, destination.string()) != static_cast<uint64_t>(file.record_count) ||
                FileContentFingerprint(destination.string()) !=
                    FileContentFingerprint(source_parquets.at(found->second)))
            {
                throw IOException("Recovered Iceberg data file differs from staged content: " + file.file_path);
            }
            rows += static_cast<uint64_t>(file.record_count);
            expected.erase(found);
        }
        if (!expected.empty())
        {
            throw IOException("Incomplete recovered Iceberg generation: " + identifier.ToString());
        }
        return make_commit(recovered, rows);
    }

    std::vector<std::shared_ptr<DataFile>> data_files;
    data_files.reserve(source_parquets.size());
    uint64_t total_rows = 0;
    for (idx_t i = 0; i < source_parquets.size(); ++i)
    {
        const auto& source = source_parquets[i];
        const auto destination = destination_for(i);
        const auto source_hash = FileContentFingerprint(source);
        std::error_code error;
        if (fs::exists(destination))
        {
            if (FileContentFingerprint(destination.string()) != source_hash)
            {
                throw IOException("Existing immutable Iceberg data file differs from staged content: " +
                                  destination.string());
            }
        }
        else
        {
            const fs::path pending = destination.string() + ".pending";
            fs::remove(pending, error);
            if (error)
            {
                throw IOException("Remove abandoned Iceberg pending copy: " + error.message());
            }
            fs::copy_file(source, pending, fs::copy_options::none, error);
            if (error)
            {
                throw IOException("Copy Iceberg data file to staging: " + error.message());
            }
            if (FileContentFingerprint(pending.string()) != source_hash)
            {
                throw IOException("Iceberg staged data file checksum mismatch: " + pending.string());
            }
            fs::rename(pending, destination);
        }
        const auto rows = ParquetRowCount(context, destination.string());
        const auto bytes = fs::file_size(destination);
        if (rows > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ||
            bytes > static_cast<uintmax_t>(std::numeric_limits<int64_t>::max()) ||
            rows > std::numeric_limits<uint64_t>::max() - total_rows)
        {
            throw IOException("Iceberg data-file metadata exceeds supported integer range: " + destination.string());
        }
        total_rows += rows;
        auto data_file = std::make_shared<DataFile>();
        data_file->file_path = FileUri(destination.string());
        data_file->file_format = FileFormatType::kParquet;
        data_file->record_count = static_cast<int64_t>(rows);
        data_file->file_size_in_bytes = static_cast<int64_t>(bytes);
        data_file->partition_spec_id = spec->spec_id();
        data_file->partition = parts.at(i).partition;
        data_file->sort_order_id = SortOrder::kUnsortedOrderId;
        PopulateFileMetrics(context, table_name, destination.string(), *data_file);
        data_files.push_back(std::move(data_file));
    }

    auto fast_append = Take(table->NewFastAppend(), "create FastAppend for " + identifier.ToString());
    fast_append->Set(generation_key, root_snapshot_id);
    for (const auto& data_file : data_files)
    {
        fast_append->AppendFile(data_file);
    }
    Ensure(fast_append->CheckErrors(), "append Iceberg data files for " + identifier.ToString());
    Ensure(fast_append->Commit(), "commit FastAppend for " + identifier.ToString());
    Ensure(table->Refresh(), "refresh Iceberg table " + identifier.ToString());
    return make_commit(find_generation(), total_rows);
}

RootIcebergTableCommit AppendParquet(ClientContext& context, const std::shared_ptr<SqlCatalog>& catalog,
                                     const std::string& catalog_root, const std::string& root_snapshot_id,
                                     const std::string& table_name, const std::string& source_parquet)
{
    return AppendParquetFiles(context, catalog, catalog_root, root_snapshot_id, table_name, {source_parquet});
}

void WriteSnapshotsParquet(ClientContext& context, const std::string& path, const std::string& root_snapshot_id,
                           const std::vector<RootIcebergTableCommit>& tables)
{
    Connection connection(*context.db);
    if (fs::is_regular_file(path))
    {
        auto saved =
            connection.Query("SELECT table_name, iceberg_snapshot_id FROM read_parquet(" + SqlLiteral(path) + ")");
        if (!saved || saved->HasError() || saved->RowCount() != tables.size())
        {
            throw IOException("Invalid resumed Iceberg snapshots metadata");
        }
        std::unordered_map<std::string, int64_t> mapping;
        for (const auto& row : *saved)
        {
            mapping.emplace(row.GetBaseValue(0).ToString(), row.GetBaseValue(1).GetValue<int64_t>());
        }
        for (const auto& table : tables)
        {
            if (!mapping.count(table.table_name) || mapping.at(table.table_name) != table.iceberg_snapshot_id)
            {
                throw IOException("Iceberg snapshot origin changed during resume");
            }
        }
        return;
    }
    std::ostringstream values;
    for (idx_t i = 0; i < tables.size(); ++i)
    {
        if (i)
        {
            values << ',';
        }
        const auto& table = tables[i];
        values << '(' << SqlLiteral(root_snapshot_id) << ',' << SqlLiteral(table.table_name) << ','
               << table.iceberg_snapshot_id << ',' << SqlLiteral(table.metadata_location) << ','
               << SqlLiteral(table.manifest_list) << ',' << table.record_count << ')';
    }
    const auto pending = path + ".pending";
    std::error_code clear_error;
    fs::remove(pending, clear_error);
    if (clear_error)
    {
        throw IOException("Cannot remove interrupted Iceberg metadata part");
    }
    const auto sql = "COPY (SELECT col0::VARCHAR AS root_snapshot_id, col1::VARCHAR AS table_name, "
                     "col2::BIGINT AS iceberg_snapshot_id, col3::VARCHAR AS metadata_location, "
                     "col4::VARCHAR AS manifest_list, col5::BIGINT AS record_count "
                     "FROM (VALUES " +
                     values.str() + ")) TO " + SqlLiteral(pending) + " (FORMAT PARQUET, COMPRESSION ZSTD, " +
                     RootIndexFieldIdsSQL("snapshots") + ")";
    auto result = connection.Query(sql);
    if (result->HasError())
    {
        throw IOException("write root_index.snapshots part: " + result->GetError());
    }
    fs::rename(pending, path);
}

void WriteCommitParquet(ClientContext& context, const std::string& path, const std::string& root_snapshot_id,
                        const std::string& manifest_fingerprint, const std::string& dictionary_fingerprint)
{
    Connection connection(*context.db);
    if (fs::is_regular_file(path))
    {
        auto saved = connection.Query("SELECT root_snapshot_id, state, manifest_fingerprint, dictionary_fingerprint "
                                      "FROM read_parquet(" +
                                      SqlLiteral(path) + ")");
        if (!saved || saved->HasError() || saved->RowCount() != 1)
        {
            throw IOException("Invalid resumed Iceberg commit receipt");
        }
        auto row = saved->Fetch();
        if (row->GetValue(0, 0).ToString() != root_snapshot_id || row->GetValue(1, 0).ToString() != "COMMITTED" ||
            row->GetValue(2, 0).ToString() != manifest_fingerprint ||
            row->GetValue(3, 0).ToString() != dictionary_fingerprint)
        {
            throw IOException("Iceberg commit receipt differs from original request");
        }
        return;
    }
    const auto pending = path + ".pending";
    std::error_code clear_error;
    fs::remove(pending, clear_error);
    if (clear_error)
    {
        throw IOException("Cannot remove interrupted Iceberg commit part");
    }
    const auto now_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    const auto sql = "COPY (SELECT " + SqlLiteral(root_snapshot_id) +
                     "::VARCHAR AS root_snapshot_id, "
                     "'COMMITTED'::VARCHAR AS state, " +
                     SqlLiteral(manifest_fingerprint) + "::VARCHAR AS manifest_fingerprint, " +
                     SqlLiteral(dictionary_fingerprint) + "::VARCHAR AS dictionary_fingerprint, " +
                     std::to_string(now_ns) + "::BIGINT AS committed_at_ns) TO " + SqlLiteral(pending) +
                     " (FORMAT PARQUET, COMPRESSION ZSTD, " + RootIndexFieldIdsSQL("commits") + ")";
    auto result = connection.Query(sql);
    if (result->HasError())
    {
        throw IOException("write root_index.commits part: " + result->GetError());
    }
    fs::rename(pending, path);
}

} // namespace

RootIcebergCommitResult PublishRootIndexStagingToIceberg(
    ClientContext& context, const std::string& catalog_root, const std::string& root_snapshot_id,
    const std::string& staging_dir, const std::string& manifest_fingerprint, const std::string& dictionary_fingerprint,
    const std::function<void(uint64_t, uint64_t)>& progress)
{
    if (catalog_root.empty())
    {
        throw InvalidInputException("Iceberg catalog folder is required");
    }
    if (root_snapshot_id.empty())
    {
        throw InvalidInputException("ROOT snapshot id is required");
    }
    const auto root = fs::path(AbsolutePath(catalog_root));
    EnsureDirectory(root / "warehouse");
    const auto staging = fs::path(AbsolutePath(staging_dir));
    auto catalog = OpenCatalog(root.string());
    const Namespace ns{{"root_index"}};
    const auto ns_exists = Take(catalog->NamespaceExists(ns), "check root_index namespace");
    if (!ns_exists)
    {
        Ensure(catalog->CreateNamespace(ns, {}), "create root_index namespace");
    }
    RootIcebergCommitResult result;
    result.catalog_root = root.string();
    result.root_snapshot_id = root_snapshot_id;
    const auto paths_part = staging / "root_path_sources.parquet";
    const auto members_part = staging / "root_generation_sources.parquet";
    const uint64_t total_steps = 6 + static_cast<uint64_t>(fs::exists(paths_part)) +
                                static_cast<uint64_t>(fs::exists(members_part));
    uint64_t completed_steps = 0;
    const auto advance = [&](const std::string& table_name)
    {
        if (progress)
        {
            progress(++completed_steps, total_steps);
        }
        const auto* failpoint = std::getenv("ROOT4DUCKDB_TEST_FAIL_AFTER_ICEBERG_TABLE");
        if (failpoint && table_name == failpoint)
        {
            throw IOException("Test interruption after committed Iceberg table " + table_name);
        }
    };
    const std::vector<std::pair<std::string, std::vector<std::string>>> base_parts{
        {"files", ListCommittedParts(staging, "root_files.parquet")},
        {"schemas", {(staging / "root_schemas.parquet").string()}},
        {"access", {(staging / "root_access_levels.parquet").string()}},
        {"baskets", ListCommittedParts(staging, "root_baskets.parquet")},
    };
    if (base_parts.front().second.empty())
    {
        if (!base_parts.back().second.empty() || !fs::is_regular_file(members_part))
        {
            throw IOException("Incomplete ROOT metadata parts");
        }
        result.tables = ReuseParentTables(context, catalog, root.string(), staging, root_snapshot_id);
        for (const auto& table : result.tables)
        {
            advance(table.table_name);
        }
    }
    else
    {
        for (const auto& [table_name, parquet] : base_parts)
        {
            result.tables.push_back(
                AppendParquetFiles(context, catalog, root.string(), root_snapshot_id, table_name, parquet));
            advance(table_name);
        }
    }
    if (fs::is_regular_file(members_part))
    {
        result.tables.push_back(
            AppendParquet(context, catalog, root.string(), root_snapshot_id, "generation_sources",
                          members_part.string()));
        advance("generation_sources");
    }
    if (fs::exists(paths_part))
    {
        result.tables.push_back(
            AppendParquet(context, catalog, root.string(), root_snapshot_id, "path_sources", paths_part.string()));
        advance("path_sources");
    }
    const auto snapshots_part = (staging / "root_iceberg_snapshots.parquet").string();
    WriteSnapshotsParquet(context, snapshots_part, root_snapshot_id, result.tables);
    result.tables.push_back(
        AppendParquet(context, catalog, root.string(), root_snapshot_id, "snapshots", snapshots_part));
    advance("snapshots");
    // COMMITTED is deliberately last: it is the reader visibility boundary.
    const auto commits_part = (staging / "root_iceberg_commits.parquet").string();
    WriteCommitParquet(context, commits_part, root_snapshot_id, manifest_fingerprint, dictionary_fingerprint);
    result.tables.push_back(AppendParquet(context, catalog, root.string(), root_snapshot_id, "commits", commits_part));
    advance("commits");
    return result;
}

} // namespace duckdb::rootlake
