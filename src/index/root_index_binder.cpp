#include "root4duckdb/index/root_index_binder.hpp"
#include "root4duckdb/index/root_index_bind_data.hpp"
#include "root4duckdb/core/root_text.hpp"
#include "root4duckdb/index/root_index_pipeline_utils.hpp"
namespace duckdb::rootlake
{

unique_ptr<FunctionData> RootIndexBinder::Bind(TableFunctionBindInput& input, vector<LogicalType>& return_types,
                                               vector<string>& return_names) const
{
    auto result = make_uniq<BuildIndexBindData>();
    result->root_glob = input.inputs[0].ToString();
    result->tree_name = input.inputs[1].ToString();
    result->logical_path = input.inputs[2].ToString();
    result->logical_paths = ParseLogicalPaths(result->logical_path);
    result->logical_path = JoinStrings(result->logical_paths, ",");
    result->output_dir = input.inputs[3].ToString();
    auto it = input.named_parameters.find("dictionary");
    if (it != input.named_parameters.end())
    {
        result->dictionary = it->second.ToString();
    }
    it = input.named_parameters.find("reader_mode");
    if (it != input.named_parameters.end())
    {
        result->root_access.reader_mode = ParseRootReaderMode(it->second.ToString());
    }
    it = input.named_parameters.find("raw_validation_entries");
    if (it != input.named_parameters.end())
    {
        result->root_access.validation_entries = it->second.GetValue<uint32_t>();
    }
    it = input.named_parameters.find("raw_max_entry_bytes");
    if (it != input.named_parameters.end())
    {
        result->root_access.max_entry_bytes = it->second.GetValue<uint64_t>();
    }
    it = input.named_parameters.find("raw_max_values_per_entry");
    if (it != input.named_parameters.end())
    {
        result->root_access.max_values_per_entry = it->second.GetValue<uint64_t>();
    }
    it = input.named_parameters.find("tree_cache_bytes");
    if (it != input.named_parameters.end())
    {
        result->root_access.tree_cache_bytes = it->second.GetValue<uint64_t>();
    }
    it = input.named_parameters.find("bloom_bytes");
    if (it != input.named_parameters.end())
    {
        result->bloom_bytes = it->second.GetValue<uint32_t>();
        result->has_bloom_bytes = true;
    }
    it = input.named_parameters.find("bloom_false_positive_rate");
    if (it != input.named_parameters.end())
    {
        result->bloom_false_positive_rate = it->second.GetValue<double>();
    }
    it = input.named_parameters.find("index_threads");
    if (it != input.named_parameters.end())
    {
        result->index_threads = it->second.GetValue<uint32_t>();
        result->has_index_threads = true;
    }
    it = input.named_parameters.find("max_in_flight_files");
    if (it != input.named_parameters.end())
    {
        result->max_in_flight_files = it->second.GetValue<uint32_t>();
        result->has_max_in_flight_files = true;
    }
    it = input.named_parameters.find("memory_budget_bytes");
    if (it != input.named_parameters.end())
    {
        result->memory_budget_bytes = it->second.GetValue<uint64_t>();
        result->has_memory_budget_bytes = true;
    }
    it = input.named_parameters.find("estimated_worker_bytes");
    if (it != input.named_parameters.end())
    {
        result->estimated_worker_bytes = it->second.GetValue<uint64_t>();
        result->has_estimated_worker_bytes = true;
    }
    it = input.named_parameters.find("metadata_flush_bytes");
    if (it != input.named_parameters.end())
    {
        result->metadata_flush_bytes = it->second.GetValue<uint64_t>();
        result->has_metadata_flush_bytes = true;
    }
    it = input.named_parameters.find("chunk_id");
    if (it != input.named_parameters.end())
    {
        result->chunk_id = it->second.ToString();
    }
    it = input.named_parameters.find("manifest_fingerprint");
    if (it != input.named_parameters.end())
    {
        result->manifest_fingerprint = it->second.ToString();
    }
    it = input.named_parameters.find("dictionary_fingerprint");
    if (it != input.named_parameters.end())
    {
        result->dictionary_fingerprint = it->second.ToString();
    }
    std::string dictionary_cleanup;
    it = input.named_parameters.find("dictionary_cleanup");
    if (it != input.named_parameters.end())
    {
        dictionary_cleanup = it->second.ToString();
    }
    result->root_access.dictionary_cleanup_mode = ParseDictionaryCleanupMode(dictionary_cleanup);
    it = input.named_parameters.find("overwrite");
    if (it != input.named_parameters.end())
    {
        result->overwrite = it->second.GetValue<bool>();
    }
    it = input.named_parameters.find("allow_partial");
    if (it != input.named_parameters.end())
    {
        result->allow_partial = it->second.GetValue<bool>();
    }
    it = input.named_parameters.find("resume");
    if (it != input.named_parameters.end())
    {
        result->resume = it->second.GetValue<bool>();
    }
    it = input.named_parameters.find("allow_source_removal");
    if (it != input.named_parameters.end())
    {
        result->allow_source_removal = it->second.GetValue<bool>();
    }
    it = input.named_parameters.find("dry_run");
    if (it != input.named_parameters.end())
    {
        result->dry_run = it->second.GetValue<bool>();
    }
    it = input.named_parameters.find("update_mode");
    if (it != input.named_parameters.end())
    {
        result->has_update_mode = true;
        result->update_mode = it->second.ToString();
    }
    it = input.named_parameters.find("catalog_mode");
    if (it != input.named_parameters.end())
    {
        result->catalog_mode = it->second.ToString();
    }
    if (result->catalog_mode == "local")
    {
        result->catalog_mode = "sqlite";
    }
    if (result->catalog_mode != "sqlite" && result->catalog_mode != "external")
    {
        throw InvalidInputException("Only native Iceberg publication or explicit "
                                    "external checkpoint staging is supported");
    }
    if (result->output_dir.empty())
    {
        throw InvalidInputException("ROOT index requires an output directory");
    }
    if (result->update_mode != "replace" && result->update_mode != "extend" && result->update_mode != "refresh")
    {
        throw InvalidInputException("update_mode must be replace, extend or refresh");
    }
    if (result->update_mode != "replace" && (result->catalog_mode != "sqlite" || result->allow_partial))
    {
        throw InvalidInputException("Incremental ROOT indexing requires native Iceberg and allow_partial=false");
    }
    if (result->allow_source_removal && result->update_mode != "refresh")
    {
        throw InvalidInputException("allow_source_removal requires update_mode=refresh");
    }
    if (result->bloom_bytes > 16U * 1024U * 1024U)
    {
        throw InvalidInputException("bloom_bytes exceeds the 16 MiB per-basket safety limit");
    }
    if (!(result->bloom_false_positive_rate > 0.0 && result->bloom_false_positive_rate < 1.0))
    {
        throw InvalidInputException("bloom_false_positive_rate must be between 0 and 1");
    }
    if (result->has_estimated_worker_bytes && result->estimated_worker_bytes == 0)
    {
        throw InvalidInputException("estimated_worker_bytes must be positive");
    }
    if (result->has_metadata_flush_bytes && result->metadata_flush_bytes < 16ULL * 1024ULL * 1024ULL)
    {
        throw InvalidInputException("metadata_flush_bytes must be at least 16 MiB");
    }
    result->root_access.Validate();
    return_names = {"file_path",
                    "file_id",
                    "schema_id",
                    "entries",
                    "flattened_values",
                    "baskets",
                    "status",
                    "message",
                    "snapshot_id",
                    "snapshot_dir",
                    "requested_threads",
                    "effective_threads",
                    "published",
                    "publish_mode",
                    "chunk_id",
                    "manifest_fingerprint",
                    "dictionary_fingerprint"};
    return_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::VARCHAR,  LogicalType::UBIGINT,
                    LogicalType::UBIGINT, LogicalType::UBIGINT, LogicalType::VARCHAR,  LogicalType::VARCHAR,
                    LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::UINTEGER, LogicalType::UINTEGER,
                    LogicalType::BOOLEAN, LogicalType::VARCHAR, LogicalType::VARCHAR,  LogicalType::VARCHAR,
                    LogicalType::VARCHAR};
    return result;
}

} // namespace duckdb::rootlake
