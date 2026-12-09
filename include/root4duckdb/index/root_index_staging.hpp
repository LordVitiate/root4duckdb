#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_STAGING_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_STAGING_HPP

#include "root4duckdb/index/root_index_bind_data.hpp"
#include "root4duckdb/index/root_index_build_options.hpp"

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace duckdb::rootlake
{

nlohmann::json BuildRootIndexIdentity(const BuildIndexBindData& bind, const RootIndexBuildOptions& options,
                                      const std::vector<std::string>& files, const std::string& dataset_id);
bool ReadRootIndexResumeRequest(const std::filesystem::path& candidate, const nlohmann::json& identity,
                                std::string& snapshot_id);
std::filesystem::path FindRootIndexResumeCandidate(const std::filesystem::path& staging_root,
                                                   const nlohmann::json& identity, std::string& snapshot_id);
void WriteRootIndexResumeRequest(const std::filesystem::path& staging, const nlohmann::json& identity,
                                 const std::string& snapshot_id);
idx_t NextRootIndexCheckpointWorkerId(const std::filesystem::path& parts);
void PreserveFailedRootIndexStaging(const BuildIndexBindData& bind, const std::filesystem::path& staging_root,
                                    const std::filesystem::path& staging, const std::string& snapshot_id);

} // namespace duckdb::rootlake

#endif
