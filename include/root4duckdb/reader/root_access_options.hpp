#ifndef ROOT4DUCKDB_READER_ROOT_ACCESS_OPTIONS_HPP
#define ROOT4DUCKDB_READER_ROOT_ACCESS_OPTIONS_HPP

#include "root4duckdb/reader/root_object_context.hpp"
#include "root4duckdb/serialized/root_reader_mode.hpp"

#include <cstdint>
#include <string>

namespace duckdb::rootlake
{

/// Shared access limits and cleanup policy for scans and index builds.
struct RootAccessOptions
{
    RootReaderMode reader_mode = RootReaderMode::AUTO;
    uint32_t validation_entries = 0;
    uint64_t max_entry_bytes = 64ULL * 1024ULL * 1024ULL;
    uint64_t max_values_per_entry = 10ULL * 1024ULL * 1024ULL;
    uint64_t tree_cache_bytes = 64ULL * 1024ULL * 1024ULL;
    bool enable_all_branches_on_fallback = false;
    bool capture_compression_sections = false;
    RootDictionaryCleanupMode dictionary_cleanup_mode = RootDictionaryCleanupMode::FULL;
    std::string operation = "read";

    void Validate() const;
};

using RootPathReaderOptions = RootAccessOptions;

} // namespace duckdb::rootlake

#endif
