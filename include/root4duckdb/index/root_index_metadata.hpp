#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_METADATA_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_METADATA_HPP

#include "duckdb/common/common.hpp"
#include "root4duckdb/index/root_file_index_metadata.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace duckdb
{
class DatabaseInstance;

namespace rootlake
{

/// Flushes typed worker metadata into bounded Parquet segments.
class RootIndexMetadataWriter
{
  public:
    RootIndexMetadataWriter(DatabaseInstance& database, std::string parts_root, idx_t worker_id, uint64_t flush_bytes);
    ~RootIndexMetadataWriter();

    RootIndexMetadataWriter(const RootIndexMetadataWriter&) = delete;
    RootIndexMetadataWriter& operator=(const RootIndexMetadataWriter&) = delete;

    /// Appends one file's typed metadata rows.
    void Append(const RootFileIndexMetadata& metadata, const std::string& file_path, const std::string& file_id,
                const std::string& schema_id, uint64_t entries, uint64_t flattened_values, uint64_t baskets);
    /// Flushes remaining rows and closes the writer.
    void Finish();

  private:
    class Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace rootlake
} // namespace duckdb

#endif
