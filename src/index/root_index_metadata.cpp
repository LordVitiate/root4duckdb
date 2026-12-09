#include "root4duckdb/index/root_index_metadata.hpp"
#include "root4duckdb/index/root_index_schema.hpp"
#include "root4duckdb/index/root_index_pipeline_utils.hpp"

#include "root4duckdb/core/root_lake_common.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/main/appender.hpp"
#include "duckdb/main/connection.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

namespace duckdb::rootlake
{

namespace fs = std::filesystem;

namespace
{

static void AppendValues(Appender& appender, const std::vector<Value>& values)
{
    appender.BeginRow();
    for (const auto& value : values)
    {
        appender.Append<Value>(value);
    }
    appender.EndRow();
}

static Value NullableDouble(bool present, double value)
{
    return present ? Value::DOUBLE(value) : Value(LogicalType::DOUBLE);
}

static Value NullableBlob(const std::string& value)
{
    return value.empty() ? Value(LogicalType::BLOB) : Value::BLOB_RAW(value);
}

} // namespace

class RootIndexMetadataWriter::Impl
{
  public:
    Impl(DatabaseInstance& database_p, std::string parts_root_p, idx_t worker_id_p, uint64_t flush_bytes_p)
        : connection(database_p),
          part_dir(fs::path(std::move(parts_root_p)) / ("worker-" + std::to_string(worker_id_p))),
          flush_bytes(std::max<uint64_t>(16ULL * 1024ULL * 1024ULL, flush_bytes_p))
    {
        fs::create_directories(part_dir);
        CreateBuffers();
    }
    void Append(const RootFileIndexMetadata& metadata, const nlohmann::json& file_status)
    {
        if (finished)
        {
            throw InternalException("Cannot append after RootIndexMetadataWriter::Finish");
        }
        Run("BEGIN TRANSACTION", "begin typed metadata append");
        try
        {
            Appender files(connection, "root_index_files");
            for (const auto& row : metadata.files)
            {
                AppendValues(files, {Value::UINTEGER(row.index_version),
                                     Value(row.dataset_id),
                                     Value(row.snapshot_id),
                                     Value(row.file_id),
                                     Value(row.root_uri),
                                     Value(row.tree_name),
                                     Value(row.schema_id),
                                     Value(row.column_id),
                                     Value::UBIGINT(row.event_base),
                                     Value::UBIGINT(row.total_entries),
                                     Value::UBIGINT(row.file_size),
                                     Value::BIGINT(row.mtime_ns),
                                     NullableDouble(row.has_minmax, row.min_value),
                                     NullableDouble(row.has_minmax, row.max_value),
                                     Value::UBIGINT(row.value_count),
                                     Value::UBIGINT(row.null_count),
                                     Value::UBIGINT(row.nan_count),
                                     Value::UBIGINT(row.pos_inf_count),
                                     Value::UBIGINT(row.neg_inf_count),
                                     Value::UBIGINT(row.basket_count)});
            }
            files.Close();
            Appender schemas(connection, "root_index_schemas");
            for (const auto& row : metadata.schemas)
            {
                AppendValues(schemas, {Value::UINTEGER(row.index_version), Value(row.schema_id), Value(row.column_id),
                                       Value(row.logical_path), Value(row.root_class), Value(row.root_type),
                                       Value(row.duckdb_type), Value(row.access_plan_id), Value(row.index_signature),
                                       Value::UINTEGER(row.container_depth)});
            }
            schemas.Close();
            Appender access(connection, "root_index_access");
            for (const auto& row : metadata.access)
            {
                AppendValues(access, {Value::UINTEGER(row.index_version), Value(row.access_plan_id),
                                      Value::UINTEGER(row.level_no), Value(row.field_name), Value(row.root_type),
                                      Value::BIGINT(row.offset_in_parent), Value::BIGINT(row.cumulative_offset),
                                      Value::BOOLEAN(row.is_pointer), Value::BOOLEAN(row.is_container),
                                      Value::BOOLEAN(row.is_primitive), Value::BOOLEAN(row.is_string),
                                      Value::BOOLEAN(row.is_fixed_array), Value::UINTEGER(row.array_rank),
                                      Value::UBIGINT(row.array_length), Value(row.array_dimensions),
                                      Value::UINTEGER(row.element_size)});
            }
            access.Close();
            Appender baskets(connection, "root_index_baskets");
            for (const auto& row : metadata.baskets)
            {
                AppendValues(baskets, {Value::UINTEGER(row.index_version),
                                       Value(row.snapshot_id),
                                       Value(row.file_id),
                                       Value(row.column_id),
                                       Value::UINTEGER(row.basket_id),
                                       Value(row.basket_branch_name),
                                       Value(row.basket_branch_mode),
                                       Value::UBIGINT(row.entry_begin),
                                       Value::UBIGINT(row.entry_end),
                                       Value::UBIGINT(row.event_base),
                                       Value::UBIGINT(row.flat_value_begin),
                                       Value::UBIGINT(row.value_count),
                                       Value::UBIGINT(row.physical_offset),
                                       Value::UINTEGER(row.key_length),
                                       Value::UINTEGER(row.compressed_size),
                                       Value::UINTEGER(row.uncompressed_size),
                                       Value::UINTEGER(row.compression),
                                       NullableDouble(row.has_minmax, row.min_value),
                                       NullableDouble(row.has_minmax, row.max_value),
                                       Value::UBIGINT(row.null_count),
                                       Value::UBIGINT(row.nan_count),
                                       Value::UBIGINT(row.pos_inf_count),
                                       Value::UBIGINT(row.neg_inf_count),
                                       NullableBlob(row.bloom_filter),
                                       NullableBlob(row.section_map)});
            }
            baskets.Close();
            Run("COMMIT", "commit typed metadata append");
        }
        catch (...)
        {
            auto rollback = connection.Query("ROLLBACK");
            (void)rollback;
            throw;
        }
        checkpoint_files.push_back(file_status);
        buffered_bytes += metadata.EstimatedBytes();
        if (!metadata.files.empty())
        {
            ++buffered_files;
        }
        if (buffered_bytes >= flush_bytes)
        {
            Flush();
        }
    }
    void Finish()
    {
        if (finished)
        {
            return;
        }
        Flush();
        finished = true;
    }

  private:
    void CreateBuffers()
    {
        for (const auto* table : {"files", "schemas", "access", "baskets"})
        {
            Run("CREATE TEMP TABLE root_index_" + std::string(table) + " (" + RootIndexColumnDefinitions(table) + ")",
                "create typed metadata buffer");
        }
    }
    void Run(const std::string& sql, const std::string& label)
    {
        auto result = connection.Query(sql);
        EnsureQueryOK(*result, label);
    }
    void FlushTable(const fs::path& checkpoint, const std::string& table, const std::string& file_prefix, bool distinct)
    {
        const auto path = checkpoint / (file_prefix + ".parquet");
        const auto name = table.substr(std::string("root_index_").size());
        Run("COPY (SELECT " + std::string(distinct ? "DISTINCT " : "") + RootIndexParquetProjection(name) +
                " FROM " + table + ") TO " + SqlLiteral(path.string()) +
                " (FORMAT PARQUET, COMPRESSION ZSTD, ROW_GROUP_SIZE 262144, " + RootIndexFieldIdsSQL(name) + ")",
            "flush " + file_prefix + " Parquet segment");
    }
    void Flush()
    {
        if (buffered_files == 0)
        {
            return;
        }
        // Do not expose partial batches: rename the complete directory on the
        // same filesystem after all four Parquet files and the receipt exist.
        const auto pending = part_dir / (".pending-" + std::to_string(segment));
        const auto committed = part_dir / ("segment-" + std::to_string(segment));
        if (fs::exists(pending) || fs::exists(committed) || !fs::create_directory(pending))
        {
            throw IOException("ROOT metadata checkpoint directory already exists: " + pending.string());
        }
        FlushTable(pending, "root_index_files", "root_files", false);
        FlushTable(pending, "root_index_schemas", "root_schemas", true);
        FlushTable(pending, "root_index_access", "root_access_levels", true);
        FlushTable(pending, "root_index_baskets", "root_baskets", false);
        nlohmann::json receipt = {{"format", "root4duckdb-segment-v1"}, {"files", checkpoint_files}};
        nlohmann::json checksums = nlohmann::json::object();
        for (const auto& table : {"root_files", "root_schemas", "root_access_levels", "root_baskets"})
        {
            const auto filename = std::string(table) + ".parquet";
            checksums[filename] = FileContentFingerprint((pending / filename).string());
        }
        receipt["checksums"] = std::move(checksums);
        {
            std::ofstream out(pending / "checkpoint.json", std::ios::binary);
            if (!out || !(out << receipt.dump() << '\n'))
            {
                throw IOException("Cannot write ROOT metadata checkpoint receipt");
            }
        }
        fs::rename(pending, committed);
        checkpoint_files.clear();
        // Recreate buffers; DELETE retains old row versions and defeats memory bounds.
        Run("DROP TABLE root_index_files", "drop typed files buffer");
        Run("DROP TABLE root_index_schemas", "drop typed schemas buffer");
        Run("DROP TABLE root_index_access", "drop typed access buffer");
        Run("DROP TABLE root_index_baskets", "drop typed baskets buffer");
        CreateBuffers();
        ++segment;
        buffered_bytes = 0;
        buffered_files = 0;
    }
    std::vector<nlohmann::json> checkpoint_files;
    Connection connection;
    fs::path part_dir;
    uint64_t flush_bytes;
    uint64_t buffered_bytes = 0;
    uint64_t buffered_files = 0;
    idx_t segment = 0;
    bool finished = false;
};

RootIndexMetadataWriter::RootIndexMetadataWriter(DatabaseInstance& database, std::string parts_root, idx_t worker_id,
                                                 uint64_t flush_bytes)
    : impl(std::make_unique<Impl>(database, std::move(parts_root), worker_id, flush_bytes))
{
}

RootIndexMetadataWriter::~RootIndexMetadataWriter() = default;

void RootIndexMetadataWriter::Append(const RootFileIndexMetadata& metadata, const std::string& file_path,
                                     const std::string& file_id, const std::string& schema_id, uint64_t entries,
                                     uint64_t flattened_values, uint64_t baskets)
{
    if (metadata.files.empty())
    {
        throw IOException("ROOT metadata checkpoint cannot record a file without metadata");
    }
    const auto& first = metadata.files.front();
    nlohmann::json receipt = {{"file_path", file_path},
                              {"file_id", file_id},
                              {"schema_id", schema_id},
                              {"entries", entries},
                              {"flattened_values", flattened_values},
                              {"baskets", baskets},
                              {"event_base", first.event_base},
                              {"file_size", first.file_size},
                              {"mtime_ns", first.mtime_ns},
                              {"snapshot_id", first.snapshot_id}};
    impl->Append(metadata, receipt);
}

void RootIndexMetadataWriter::Finish()
{
    impl->Finish();
}

} // namespace duckdb::rootlake
