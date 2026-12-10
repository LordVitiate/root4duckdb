#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_BIND_DATA_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_BIND_DATA_HPP

#include "root4duckdb/reader/root_access_options.hpp"
#include "duckdb/function/table_function.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

struct BuildIndexBindData final : public TableFunctionData
{
    unique_ptr<FunctionData> Copy() const override;
    bool Equals(const FunctionData& other) const override;
    bool SupportStatementCache() const override;

    std::string root_glob;
    std::string tree_name;
    std::string logical_path;
    std::vector<std::string> logical_paths;
    std::string output_dir;
    std::string dictionary;
    uint32_t bloom_bytes = 0;
    double bloom_false_positive_rate = 0.01;
    uint32_t index_threads = 0;
    uint32_t max_in_flight_files = 0;
    uint64_t memory_budget_bytes = 0;
    uint64_t estimated_worker_bytes = 512ULL * 1024ULL * 1024ULL;
    uint64_t metadata_flush_bytes = 128ULL * 1024ULL * 1024ULL;
    RootAccessOptions root_access;
    bool has_bloom_bytes = false;
    bool has_index_threads = false;
    bool has_max_in_flight_files = false;
    bool has_memory_budget_bytes = false;
    bool has_estimated_worker_bytes = false;
    bool has_metadata_flush_bytes = false;
    std::string chunk_id;
    std::string manifest_fingerprint;
    std::string dictionary_fingerprint;
    bool overwrite = false;
    bool allow_partial = false;
    bool resume = false;
    bool allow_source_removal = false;
    bool dry_run = false;
    bool has_update_mode = false;
    std::string update_mode = "replace";
    std::string catalog_mode = "sqlite";
};

} // namespace duckdb::rootlake

#endif
