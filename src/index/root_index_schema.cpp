#include "root4duckdb/index/root_index_schema.hpp"

#include <map>
#include <stdexcept>
#include <string_view>

namespace duckdb::rootlake
{

const char* RootIndexField::PhysicalType() const
{
    const std::string_view type(staging_type);
    return type == "UINTEGER" || type == "UBIGINT" ? "BIGINT" : staging_type;
}

const std::vector<RootIndexField>& RootIndexFields(const std::string& table)
{
    static const std::map<std::string, std::vector<RootIndexField>> schemas{
        {"files", {
            {1, "index_version", "UINTEGER"},
            {2, "dataset_id", "VARCHAR"},
            {3, "snapshot_id", "VARCHAR"},
            {4, "file_id", "VARCHAR"},
            {5, "root_uri", "VARCHAR"},
            {6, "tree_name", "VARCHAR"},
            {7, "schema_id", "VARCHAR"},
            {8, "column_id", "VARCHAR"},
            {9, "event_base", "UBIGINT"},
            {10, "total_entries", "UBIGINT"},
            {11, "file_size", "UBIGINT"},
            {12, "mtime_ns", "BIGINT"},
            {13, "min_value", "DOUBLE"},
            {14, "max_value", "DOUBLE"},
            {15, "value_count", "UBIGINT"},
            {16, "null_count", "UBIGINT"},
            {17, "nan_count", "UBIGINT"},
            {18, "pos_inf_count", "UBIGINT"},
            {19, "neg_inf_count", "UBIGINT"},
            {20, "basket_count", "UBIGINT"}}},
        {"schemas", {
            {1, "index_version", "UINTEGER"},
            {2, "schema_id", "VARCHAR"},
            {3, "column_id", "VARCHAR"},
            {4, "logical_path", "VARCHAR"},
            {5, "root_class", "VARCHAR"},
            {6, "root_type", "VARCHAR"},
            {7, "duckdb_type", "VARCHAR"},
            {8, "access_plan_id", "VARCHAR"},
            {9, "index_signature", "VARCHAR"},
            {10, "container_depth", "UINTEGER"}}},
        {"access", {
            {1, "index_version", "UINTEGER"},
            {2, "access_plan_id", "VARCHAR"},
            {3, "level_no", "UINTEGER"},
            {4, "field_name", "VARCHAR"},
            {5, "root_type", "VARCHAR"},
            {6, "offset_in_parent", "BIGINT"},
            {7, "cumulative_offset", "BIGINT"},
            {8, "is_pointer", "BOOLEAN"},
            {9, "is_container", "BOOLEAN"},
            {10, "is_primitive", "BOOLEAN"},
            {11, "is_string", "BOOLEAN"},
            {12, "is_fixed_array", "BOOLEAN"},
            {13, "array_rank", "UINTEGER"},
            {14, "array_length", "UBIGINT"},
            {15, "array_dimensions", "VARCHAR"},
            {16, "element_size", "UINTEGER"}}},
        {"baskets", {
            {1, "index_version", "UINTEGER"},
            {2, "snapshot_id", "VARCHAR"},
            {3, "file_id", "VARCHAR"},
            {4, "column_id", "VARCHAR"},
            {5, "basket_id", "UINTEGER"},
            {6, "basket_branch_name", "VARCHAR"},
            {7, "basket_branch_mode", "VARCHAR"},
            {8, "entry_begin", "UBIGINT"},
            {9, "entry_end", "UBIGINT"},
            {10, "event_base", "UBIGINT"},
            {11, "flat_value_begin", "UBIGINT"},
            {12, "value_count", "UBIGINT"},
            {13, "physical_offset", "UBIGINT"},
            {14, "key_length", "UINTEGER"},
            {15, "compressed_size", "UINTEGER"},
            {16, "uncompressed_size", "UINTEGER"},
            {17, "compression", "UINTEGER"},
            {18, "min_value", "DOUBLE"},
            {19, "max_value", "DOUBLE"},
            {20, "null_count", "UBIGINT"},
            {21, "nan_count", "UBIGINT"},
            {22, "pos_inf_count", "UBIGINT"},
            {23, "neg_inf_count", "UBIGINT"},
            {24, "bloom_filter", "BLOB"},
            {25, "section_map", "BLOB"}}},
        {"generation_sources", {
            {1, "snapshot_id", "VARCHAR"},
            {2, "dataset_id", "VARCHAR"},
            {3, "root_uri", "VARCHAR"},
            {4, "tree_name", "VARCHAR"},
            {5, "logical_path", "VARCHAR"},
            {6, "column_id", "VARCHAR"},
            {7, "file_id", "VARCHAR"},
            {8, "physical_snapshot_id", "VARCHAR"},
            {9, "event_base", "UBIGINT"},
            {10, "total_entries", "UBIGINT"},
            {11, "file_size", "UBIGINT"},
            {12, "mtime_ns", "BIGINT"},
            {13, "source_device", "VARCHAR"},
            {14, "source_inode", "VARCHAR"},
            {15, "source_ctime_ns", "BIGINT"},
            {16, "identity_available", "BOOLEAN"},
            {17, "schema_id", "VARCHAR"},
            {18, "value_count", "UBIGINT"},
            {19, "basket_count", "UBIGINT"},
            {20, "contract_id", "VARCHAR"}}},
        {"path_sources", {
            {1, "root_snapshot_id", "VARCHAR"},
            {2, "logical_path", "VARCHAR"},
            {3, "physical_snapshot_id", "VARCHAR"},
            {4, "parent_root_snapshot_id", "VARCHAR"}}},
        {"snapshots", {
            {1, "root_snapshot_id", "VARCHAR"},
            {2, "table_name", "VARCHAR"},
            {3, "iceberg_snapshot_id", "BIGINT"},
            {4, "metadata_location", "VARCHAR"},
            {5, "manifest_list", "VARCHAR"},
            {6, "record_count", "UBIGINT"}}},
        {"commits", {
            {1, "root_snapshot_id", "VARCHAR"},
            {2, "state", "VARCHAR"},
            {3, "manifest_fingerprint", "VARCHAR"},
            {4, "dictionary_fingerprint", "VARCHAR"},
            {5, "committed_at_ns", "BIGINT"}}}
    };
    const auto found = schemas.find(table);
    if (found == schemas.end())
    {
        throw std::invalid_argument("Unknown ROOT index table: " + table);
    }
    return found->second;
}

const RootIndexField* RootIndexPartitionField(const std::string& table)
{
    if (table != "files" && table != "baskets" && table != "generation_sources")
    {
        return nullptr;
    }
    for (const auto& field : RootIndexFields(table))
    {
        if (std::string_view(field.name) == "column_id")
        {
            return &field;
        }
    }
    throw std::logic_error("Missing ROOT index partition field");
}

std::string RootIndexColumnDefinitions(const std::string& table)
{
    std::string sql;
    for (const auto& field : RootIndexFields(table))
    {
        if (!sql.empty()) sql += ", ";
        sql += std::string(field.name) + " " + field.staging_type;
    }
    return sql;
}

std::string RootIndexParquetProjection(const std::string& table)
{
    std::string sql;
    for (const auto& field : RootIndexFields(table))
    {
        if (!sql.empty()) sql += ", ";
        if (std::string_view(field.staging_type) == field.PhysicalType())
        {
            sql += field.name;
        }
        else
        {
            sql += "CAST(" + std::string(field.name) + " AS " + field.PhysicalType() + ") AS " + field.name;
        }
    }
    return sql;
}

std::string RootIndexFieldIdsSQL(const std::string& table)
{
    std::string sql = "FIELD_IDS {";
    bool first = true;
    for (const auto& field : RootIndexFields(table))
    {
        if (!first) sql += ", ";
        first = false;
        sql += std::string(field.name) + ": " + std::to_string(field.id);
    }
    return sql + "}";
}

} // namespace duckdb::rootlake
