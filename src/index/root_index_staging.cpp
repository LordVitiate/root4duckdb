#include "root4duckdb/index/root_index_staging.hpp"

#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/index/root_index_pipeline_utils.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <utility>

namespace duckdb::rootlake
{

nlohmann::json BuildRootIndexIdentity(const BuildIndexBindData& bind, const RootIndexBuildOptions& options,
                                      const std::vector<std::string>& files, const std::string& dataset_id)
{
    return {{"format", "root4duckdb-index-request-v7"},
            {"index_version", ROOT_LAKE_INDEX_VERSION},
            {"dataset_id", dataset_id},
            {"manifest", ManifestFingerprint(files)},
            {"source_inventory", SourceInventoryFingerprint(files)},
            {"dictionary", FileContentFingerprint(bind.dictionary)},
            {"tree", bind.tree_name},
            {"paths", bind.logical_paths},
            {"catalog_mode", bind.catalog_mode},
            {"update_mode", bind.update_mode},
            {"allow_partial", bind.allow_partial},
            {"allow_source_removal", bind.allow_source_removal},
            {"bloom_bytes", options.bloom_bytes},
            {"bloom_false_positive_rate", options.bloom_false_positive_rate},
            {"reader_mode", static_cast<int>(options.root_access.reader_mode)},
            {"validation_entries", options.root_access.validation_entries},
            {"max_entry_bytes", options.root_access.max_entry_bytes},
            {"max_values_per_entry", options.root_access.max_values_per_entry}};
}

bool ReadRootIndexResumeRequest(const std::filesystem::path& candidate, const nlohmann::json& identity,
                                std::string& snapshot_id)
{
    if (std::filesystem::is_symlink(candidate) || !std::filesystem::is_directory(candidate))
    {
        return false;
    }
    std::ifstream input(candidate / "request.json", std::ios::binary);
    if (!input)
    {
        return false;
    }
    try
    {
        const auto request = nlohmann::json::parse(input);
        if (!request.is_object() || !request.contains("identity") || request.at("identity") != identity ||
            !request.contains("snapshot_id") || !request["snapshot_id"].is_string())
        {
            return false;
        }
        snapshot_id = request["snapshot_id"].get<std::string>();
        return !snapshot_id.empty() && std::all_of(snapshot_id.begin(), snapshot_id.end(),
                                                   [](unsigned char ch)
                                                   {
                                                       return std::isdigit(ch) != 0;
                                                   });
    }
    catch (...)
    {
        return false;
    }
}

std::filesystem::path FindRootIndexResumeCandidate(const std::filesystem::path& staging_root,
                                                   const nlohmann::json& identity, std::string& snapshot_id)
{
    std::vector<std::filesystem::path> candidates;
    for (const auto& entry : std::filesystem::directory_iterator(staging_root))
    {
        if (entry.path().filename().string().rfind(".staging-", 0) == 0)
        {
            candidates.push_back(entry.path());
        }
    }
    const auto failed = staging_root / "failed";
    if (std::filesystem::is_directory(failed))
    {
        for (const auto& entry : std::filesystem::directory_iterator(failed))
        {
            candidates.push_back(entry.path());
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const std::filesystem::path& left, const std::filesystem::path& right)
              {
                  return left.string() > right.string();
              });
    for (const auto& candidate : candidates)
    {
        std::string candidate_id;
        if (ReadRootIndexResumeRequest(candidate, identity, candidate_id))
        {
            snapshot_id = std::move(candidate_id);
            return candidate;
        }
    }
    return {};
}

void WriteRootIndexResumeRequest(const std::filesystem::path& staging, const nlohmann::json& identity,
                                 const std::string& snapshot_id)
{
    std::ofstream output(staging / "request.json", std::ios::binary);
    output << nlohmann::json({{"identity", identity}, {"snapshot_id", snapshot_id}}).dump(2) << '\n';
    if (!output)
    {
        throw IOException("Cannot write ROOT index recovery request");
    }
}

idx_t NextRootIndexCheckpointWorkerId(const std::filesystem::path& parts)
{
    idx_t result = 0;
    if (!std::filesystem::is_directory(parts))
    {
        return result;
    }
    for (const auto& entry : std::filesystem::directory_iterator(parts))
    {
        const auto name = entry.path().filename().string();
        if (name.rfind("worker-", 0) != 0)
        {
            continue;
        }
        try
        {
            result = std::max(result, static_cast<idx_t>(std::stoull(name.substr(7)) + 1));
        }
        catch (...)
        {
        }
    }
    return result;
}

void PreserveFailedRootIndexStaging(const BuildIndexBindData& bind, const std::filesystem::path& staging_root,
                                    const std::filesystem::path& staging, const std::string& snapshot_id)
{
    std::error_code error;
    if (!bind.output_dir.empty() && std::filesystem::exists(staging, error))
    {
        const auto failed_root = staging_root / "failed";
        std::filesystem::create_directories(failed_root, error);
        const auto failed = failed_root / (snapshot_id + "-" + TimestampId());
        error.clear();
        std::filesystem::rename(staging, failed, error);
        return;
    }
    error.clear();
    std::filesystem::remove_all(staging, error);
}

} // namespace duckdb::rootlake
