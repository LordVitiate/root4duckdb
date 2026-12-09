#include "root4duckdb/index/root_index_recovery.hpp"
#include "root4duckdb/index/root_index_pipeline_utils.hpp"

#include "root4duckdb/core/root_file_metadata.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "duckdb/main/connection.hpp"

#include <filesystem>
#include <set>

#include <nlohmann/json.hpp>

#include <limits>
#include <algorithm>
#include <fstream>
#include <unordered_map>

namespace duckdb::rootlake
{

namespace fs = std::filesystem;

namespace
{
void QuarantineIncompleteCheckpoint(const fs::path& segment)
{
    const auto rejected = segment.parent_path() / (".rejected-" + segment.filename().string());
    if (fs::exists(rejected))
    {
        throw IOException("Cannot quarantine duplicate failed ROOT metadata segment: " + rejected.string());
    }
    fs::rename(segment, rejected);
}

} // namespace

// Only restore a file after validating the immutable checkpoint receipt and
// every Parquet table. A partially written batch must never enter compaction.
void RestoreCheckpoints(DatabaseInstance& database, const fs::path& staging, const std::string& dataset_id,
                        const std::string& snapshot_id, const std::vector<RootIndexFilePlan>& plans,
                        BuildIndexGlobalState& state)
{
    const auto parts = staging / "parts";
    std::unordered_map<std::string, idx_t> by_path;
    for (idx_t i = 0; i < plans.size(); ++i)
    {
        by_path.emplace(plans[i].path, i);
    }
    Connection connection(database);
    if (!fs::is_directory(parts))
    {
        return;
    }
    for (const auto& worker : fs::directory_iterator(parts))
    {
        if (!worker.is_directory() || fs::is_symlink(worker.path()))
        {
            continue;
        }
        std::vector<fs::path> segments;
        for (const auto& entry : fs::directory_iterator(worker.path()))
        {
            if (entry.is_directory() && !fs::is_symlink(entry.path()) &&
                entry.path().filename().string().rfind("segment-", 0) == 0)
            {
                segments.push_back(entry.path());
            }
        }
        std::sort(segments.begin(), segments.end());
        for (const auto& segment : segments)
        {
            std::vector<std::pair<idx_t, RootIndexBuildStatus>> recovered;
            bool valid = true;
            try
            {
                std::ifstream file(segment / "checkpoint.json", std::ios::binary);
                if (!file)
                {
                    valid = false;
                }
                else
                {
                    const auto receipt = nlohmann::json::parse(file);
                    if (receipt.value("format", "") != "root4duckdb-segment-v1" || !receipt.contains("files") ||
                        !receipt["files"].is_array() || receipt["files"].empty() || !receipt.contains("checksums") ||
                        !receipt["checksums"].is_object())
                    {
                        valid = false;
                    }
                    if (valid)
                    {
                        for (const auto& row : receipt["files"])
                        {
                            const auto path = row.at("file_path").get<std::string>();
                            const auto id = row.at("file_id").get<std::string>();
                            const auto it = by_path.find(path);
                            if (it == by_path.end() || !plans[it->second].error.empty() ||
                                state.statuses[it->second].status == "OK" ||
                                row.at("snapshot_id").get<std::string>() != snapshot_id ||
                                row.at("event_base").get<uint64_t>() != plans[it->second].event_base ||
                                row.at("entries").get<uint64_t>() != plans[it->second].entries ||
                                id != FileId(path, row.at("file_size").get<uint64_t>(),
                                             row.at("mtime_ns").get<int64_t>()) ||
                                !plans[it->second].identity.available ||
                                row.at("file_size").get<uint64_t>() != plans[it->second].identity.size ||
                                row.at("mtime_ns").get<int64_t>() != plans[it->second].identity.mtime_ns ||
                                ReadRootSourceIdentity(path) != plans[it->second].identity)
                            {
                                valid = false;
                                break;
                            }
                            RootIndexBuildStatus status;
                            status.file_path = path;
                            status.file_id = id;
                            status.schema_id = row.at("schema_id").get<std::string>();
                            status.entries = row.at("entries").get<uint64_t>();
                            status.flattened_values = row.at("flattened_values").get<uint64_t>();
                            status.baskets = row.at("baskets").get<uint64_t>();
                            status.status = "OK";
                            status.message = "recovered validated Parquet checkpoint";
                            recovered.emplace_back(it->second, std::move(status));
                        }
                    }
                }
                for (const auto& table : {"root_files.parquet", "root_schemas.parquet", "root_access_levels.parquet",
                                          "root_baskets.parquet"})
                {
                    if (!valid)
                    {
                        break;
                    }
                    const auto filename = segment / table;
                    if (!fs::is_regular_file(filename))
                    {
                        valid = false;
                        break;
                    }
                    std::ifstream receipt_file(segment / "checkpoint.json", std::ios::binary);
                    const auto recorded = nlohmann::json::parse(receipt_file);
                    if (!recorded["checksums"].contains(table) ||
                        recorded["checksums"][table].get<std::string>() != FileContentFingerprint(filename.string()))
                    {
                        valid = false;
                        break;
                    }
                    auto check =
                        connection.Query("SELECT count(*) FROM read_parquet(" + SqlLiteral(filename.string()) + ")");
                    if (!check || check->HasError())
                    {
                        valid = false;
                    }
                }
                if (valid)
                {
                    // Match all file IDs and lineage against actual Parquet rows.
                    auto files = connection.Query(
                        "SELECT DISTINCT file_id, root_uri, event_base, total_entries, snapshot_id, dataset_id "
                        "FROM read_parquet(" +
                        SqlLiteral((segment / "root_files.parquet").string()) + ")");
                    if (!files || files->HasError())
                    {
                        valid = false;
                    }
                    else
                    {
                        std::set<std::string> matched;
                        while (auto chunk = files->Fetch())
                        {
                            for (idx_t i = 0; i < chunk->size(); ++i)
                            {
                                const auto id = chunk->GetValue(0, i).ToString();
                                const auto uri = chunk->GetValue(1, i).ToString();
                                const auto pos =
                                    std::find_if(recovered.begin(), recovered.end(),
                                                 [&](const auto& item)
                                                 {
                                                     return item.second.file_id == id && item.second.file_path == uri;
                                                 });
                                if (pos == recovered.end() ||
                                    chunk->GetValue(2, i).GetValue<uint64_t>() != plans[pos->first].event_base ||
                                    chunk->GetValue(3, i).GetValue<uint64_t>() != pos->second.entries ||
                                    chunk->GetValue(4, i).ToString() != snapshot_id ||
                                    chunk->GetValue(5, i).ToString() != dataset_id)
                                {
                                    valid = false;
                                    break;
                                }
                                matched.insert(id);
                            }
                        }
                        valid = valid && matched.size() == recovered.size();
                    }
                }
            }
            catch (...)
            {
                valid = false;
            }
            if (!valid)
            {
                QuarantineIncompleteCheckpoint(segment);
                continue;
            }
            const auto current = state.phase_current.load(std::memory_order_relaxed);
            if (recovered.size() > std::numeric_limits<idx_t>::max() - current)
            {
                throw IOException("Recovered ROOT checkpoint count exceeds supported range");
            }
            for (auto& item : recovered)
            {
                state.statuses[item.first] = std::move(item.second);
            }
            state.SetPhaseProgress(current + static_cast<idx_t>(recovered.size()));
        }
    }
}

} // namespace duckdb::rootlake
