#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_PIPELINE_UTILS_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_PIPELINE_UTILS_HPP

#include "root4duckdb/index/root_index_build_status.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace duckdb
{
class DatabaseInstance;

namespace rootlake
{

std::string TimestampId();
std::vector<std::string> ParseLogicalPaths(const std::string& raw);
std::string LogicalPathsJSON(const std::vector<std::string>& paths);
std::string FileContentFingerprint(const std::string& path);
std::string ManifestFingerprint(const std::vector<std::string>& files);
std::string SourceInventoryFingerprint(const std::vector<std::string>& files);
void WriteFailureReport(const std::filesystem::path& output_dir, const std::string& snapshot_id,
                        const std::vector<RootIndexBuildStatus>& statuses);
bool IsSafePublishTableName(const std::string& name);

} // namespace rootlake
} // namespace duckdb

#endif
