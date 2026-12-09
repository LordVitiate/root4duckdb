#include "root4duckdb/index/root_file_index_metadata.hpp"

namespace duckdb::rootlake
{
namespace
{

uint64_t StringBytes(const std::string& value)
{
    return static_cast<uint64_t>(value.capacity());
}

} // namespace

uint64_t RootFileIndexMetadata::EstimatedBytes() const
{
    uint64_t bytes =
        files.capacity() * sizeof(RootFileMetadataRow) + schemas.capacity() * sizeof(RootSchemaMetadataRow) +
        access.capacity() * sizeof(RootAccessMetadataRow) + baskets.capacity() * sizeof(RootBasketMetadataRow);
    for (const auto& row : files)
    {
        bytes += StringBytes(row.dataset_id) + StringBytes(row.snapshot_id) + StringBytes(row.file_id) +
                 StringBytes(row.root_uri) + StringBytes(row.tree_name) + StringBytes(row.schema_id) +
                 StringBytes(row.column_id);
    }
    for (const auto& row : schemas)
    {
        bytes += StringBytes(row.schema_id) + StringBytes(row.column_id) + StringBytes(row.logical_path) +
                 StringBytes(row.root_class) + StringBytes(row.root_type) + StringBytes(row.duckdb_type) +
                 StringBytes(row.access_plan_id) + StringBytes(row.index_signature);
    }
    for (const auto& row : access)
    {
        bytes += StringBytes(row.access_plan_id) + StringBytes(row.field_name) + StringBytes(row.root_type) +
                 StringBytes(row.array_dimensions);
    }
    for (const auto& row : baskets)
    {
        bytes += StringBytes(row.snapshot_id) + StringBytes(row.file_id) + StringBytes(row.column_id) +
                 StringBytes(row.basket_branch_name) + StringBytes(row.basket_branch_mode) +
                 StringBytes(row.bloom_filter) + StringBytes(row.section_map);
    }
    return bytes;
}

} // namespace duckdb::rootlake
