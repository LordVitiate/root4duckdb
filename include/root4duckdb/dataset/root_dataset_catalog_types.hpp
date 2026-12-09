#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_CATALOG_TYPES_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_CATALOG_TYPES_HPP

#include "root4duckdb/reader/root_semantic_types.hpp"

#include "duckdb/common/types.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb::rootlake
{

struct CatalogSources
{
    std::string files;
    std::string schemas;
    std::string access;
    std::string baskets;
    std::string snapshots;
    std::string commits;
    std::string path_sources;
    std::string catalog_prefix;
    std::string snapshot_id;
    bool sql_tables = false;
    bool pinned_iceberg = false;
    std::string native_catalog;
    int64_t native_files_snapshot = 0;
    int64_t native_baskets_snapshot = 0;
    int64_t native_membership_snapshot = 0;
    std::vector<std::string> native_physical_snapshots;
};

struct SchemaBinding
{
    std::string schema_id;
    std::string column_id;
    std::string root_class;
    std::string root_type;
    std::string access_plan_id;
    std::string index_signature;
    std::vector<PathLevel> expected_levels;
};

struct DatasetSchemaSet
{
    std::vector<SchemaBinding> schemas;
    std::unordered_map<std::string, idx_t> lookup;
    std::vector<std::string> index_names;
    LogicalType value_type;
};

} // namespace duckdb::rootlake

#endif
