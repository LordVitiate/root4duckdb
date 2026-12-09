#include "root4duckdb/index/root_index_publisher.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/iceberg/root_iceberg_catalog.hpp"

#include <filesystem>
#include <limits>

namespace duckdb::rootlake
{

namespace fs = std::filesystem;

void RootIndexPublisher::Publish(ClientContext& context, const BuildIndexBindData& bind, BuildIndexGlobalState& state,
                                 const fs::path& staging) const
{
    if (bind.catalog_mode == "external")
    {
        const auto destination = fs::path(bind.output_dir) / ("checkpoint-" + state.snapshot_id);
        if (fs::exists(destination))
        {
            throw IOException("ROOT worker checkpoint already exists: " + destination.string());
        }
        fs::rename(staging, destination);
        state.snapshot_dir = destination.string();
        state.published = false;
        state.publish_mode = "external-staging";
        return;
    }
    const idx_t publish_steps = 6 + static_cast<idx_t>(fs::exists(staging / "root_path_sources.parquet")) +
                                static_cast<idx_t>(fs::exists(staging / "root_generation_sources.parquet"));
    state.SetPhase(IndexBuildPhase::PUBLISHING, publish_steps);
    PublishRootIndexStagingToIceberg(context, bind.output_dir, state.snapshot_id, staging.string(),
                                    state.manifest_fingerprint, state.dictionary_fingerprint,
        [&](uint64_t completed, uint64_t total)
        {
            if (total > static_cast<uint64_t>(std::numeric_limits<idx_t>::max()) || completed > total)
            {
                throw IOException("Invalid Iceberg publication progress");
            }
            state.phase_total.store(static_cast<idx_t>(total), std::memory_order_relaxed);
            state.SetPhaseProgress(static_cast<idx_t>(completed));
        });
    fs::remove_all(staging);
    state.snapshot_dir = bind.output_dir;
    state.published = true;
    state.publish_mode = "sqlite-local";
}

} // namespace duckdb::rootlake
