#include "root4duckdb/index/root_index_coordinator.hpp"
#include "root4duckdb/index/root_index_publisher.hpp"
#include "root4duckdb/index/root_index_pipeline_utils.hpp"
#include "root4duckdb/index/root_index_compaction.hpp"
#include "root4duckdb/index/root_index_reconciliation.hpp"
#include "root4duckdb/index/root_index_recovery.hpp"
#include "root4duckdb/index/root_index_build_lock.hpp"
#include "root4duckdb/index/root_index_staging.hpp"
#include "root4duckdb/index/root_index_builder.hpp"
#include "root4duckdb/index/root_index_metadata.hpp"
#include "root4duckdb/core/root_dictionary.hpp"
#include "root4duckdb/core/root_input_resolver.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/core/root_runtime_settings.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "duckdb/main/client_context.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <limits>
#include <set>
#include <thread>
#include <cstdlib>
#include <cstdio>

namespace duckdb::rootlake
{

namespace fs = std::filesystem;

void RootIndexCoordinator::Run(ClientContext& context, TableFunctionInput& input) const
{
    auto& bind = const_cast<BuildIndexBindData&>(input.bind_data->Cast<BuildIndexBindData>());
    auto& state = input.global_state->Cast<BuildIndexGlobalState>();
    state.snapshot_id = TimestampId();
    state.publish_mode = bind.catalog_mode;
    state.chunk_id = bind.chunk_id;
    state.manifest_fingerprint = bind.manifest_fingerprint;
    state.dictionary_fingerprint = bind.dictionary_fingerprint;
    LoadRootDictionary(bind.dictionary);
    const auto files = RootInputResolver(context).Resolve(bind.root_glob);
    state.total_files.store(files.size(), std::memory_order_relaxed);
    state.SetPhase(IndexBuildPhase::INSPECTING, files.size());
    const auto index_options = ConfigureRuntime(context, bind, state, files);
    const auto dataset_id = DatasetId(bind, files);
    const fs::path staging_root(bind.output_dir);
    fs::create_directories(staging_root);
    RootIndexBuildLock build_lock(staging_root);
    auto identity = BuildRootIndexIdentity(bind, index_options, files, dataset_id);
    auto contract = identity;
    for (const auto* field : {"dataset_id", "manifest", "source_inventory", "paths", "catalog_mode",
                              "update_mode", "allow_partial", "allow_source_removal"})
    {
        contract.erase(field);
    }
    RootIndexReconciliation reconciliation(context, bind, files, contract.dump());
    if (bind.update_mode != "replace")
    {
        identity["parent_generation"] = reconciliation.Parent();
    }
    std::string recovered_id;
    const auto recoverable = bind.resume && !bind.dry_run
                                 ? FindRootIndexResumeCandidate(staging_root, identity, recovered_id)
                                 : fs::path{};
    if (!bind.has_update_mode && !reconciliation.Parent().empty() &&
        (recoverable.empty() || recovered_id != reconciliation.Parent()))
    {
        throw InvalidInputException("Existing ROOT index requires explicit update_mode: extend, refresh or replace");
    }
    if (bind.dry_run)
    {
        const auto threads = WorkerCount(context, bind, state, files.size());
        const auto plans = InspectFiles(context, index_options, files, threads, bind, state,
                                        staging_root, reconciliation);
        reconciliation.DescribeDryRun(plans, state);
        state.snapshot_id = reconciliation.Parent();
        state.snapshot_dir = bind.output_dir;
        state.publish_mode = "dry-run";
        state.SetPhase(IndexBuildPhase::COMPLETED, 1);
        state.SetPhaseProgress(1);
        return;
    }
    fs::path staging = staging_root / (".staging-" + state.snapshot_id);
    if (!recoverable.empty())
    {
        state.snapshot_id = recovered_id;
        staging = staging_root / (".staging-" + recovered_id);
        if (recoverable != staging)
        {
            if (fs::exists(staging))
            {
                throw IOException("Cannot restore ROOT index checkpoint over existing staging");
            }
            fs::rename(recoverable, staging);
        }
    }
    if (fs::exists(staging))
    {
        std::string checked_id;
        if (!bind.resume || !ReadRootIndexResumeRequest(staging, identity, checked_id) ||
            checked_id != state.snapshot_id)
        {
            throw IOException("ROOT index staging exists but cannot be safely resumed: " + staging.string());
        }
    }
    else
    {
        fs::create_directories(staging / "parts");
        WriteRootIndexResumeRequest(staging, identity, state.snapshot_id);
    }
    try
    {
        const auto thread_count = WorkerCount(context, bind, state, files.size());
        const bool committed_retry = bind.resume && !reconciliation.Parent().empty() &&
                                     reconciliation.Parent() == state.snapshot_id;
        if (committed_retry && bind.update_mode == "replace")
        {
            auto retry = bind;
            retry.update_mode = "refresh";
            reconciliation = RootIndexReconciliation(context, retry, files, contract.dump());
        }
        const auto plans = InspectFiles(context, index_options, files, thread_count, bind, state,
                                        staging_root, reconciliation);
        reconciliation.MarkReused(plans, state);
        if (reconciliation.IsNoop(plans))
        {
            fs::remove_all(staging);
            state.snapshot_id = reconciliation.Parent();
            state.snapshot_dir = bind.output_dir;
            state.published = true;
            state.publish_mode = "sqlite-local";
            state.indexed_files.store(files.size(), std::memory_order_relaxed);
            state.SetPhase(IndexBuildPhase::COMPLETED, 1);
            state.SetPhaseProgress(1);
            return;
        }
        if (committed_retry)
        {
            throw IOException("Committed ROOT index retry differs from published source membership");
        }
        state.SetPhase(IndexBuildPhase::RESTORING, files.size());
        if (bind.resume)
        {
            RestoreCheckpoints(*context.db, staging, dataset_id, state.snapshot_id, plans, state);
        }
        idx_t restored_files = 0;
        for (const auto& status : state.statuses)
        {
            restored_files += status.status == "OK";
        }
        state.indexed_files.store(restored_files, std::memory_order_relaxed);
        state.SetPhase(IndexBuildPhase::INDEXING, files.size());
        const bool has_new_work = std::any_of(plans.begin(), plans.end(), [](const auto& plan)
        {
            return plan.error.empty() && !plan.paths_to_index.empty();
        });
        if (has_new_work)
        {
            BuildFiles(context, index_options, dataset_id, staging, plans, thread_count, bind, state);
        }
        reconciliation.CompleteStatuses(plans, state);
        ValidateBuild(bind, staging_root, state);
        if (const char* failpoint = std::getenv("ROOT4DUCKDB_TEST_FAIL_AFTER_INDEX"))
        {
            if (std::string(failpoint) == "1")
            {
                throw IOException("ROOT index test interruption after durable checkpoints");
            }
        }
        if (has_new_work)
        {
            const bool compact_passthrough = bind.catalog_mode != "sqlite";
            state.SetPhase(IndexBuildPhase::COMPACTING, compact_passthrough ? 4 : 2);
            CompactRootIndexParquet(*context.db, staging.string(), compact_passthrough,
                                    [&](idx_t completed, idx_t total)
                                    {
                                        state.phase_total.store(total, std::memory_order_relaxed);
                                        state.SetPhaseProgress(completed);
                                    });
        }
        if (bind.catalog_mode == "sqlite")
        {
            reconciliation.Write(context, staging, dataset_id, plans, state);
        }
        if (SourceInventoryFingerprint(files) != identity.at("source_inventory").get<std::string>())
        {
            throw IOException("ROOT source inventory changed before index publication");
        }
        RootIndexPublisher().Publish(context, bind, state, staging);
        if (bind.catalog_mode == "external")
        {
            std::error_code cleanup_error;
            fs::remove_all(fs::path(state.snapshot_dir) / "parts", cleanup_error);
        }
        state.SetPhase(IndexBuildPhase::COMPLETED, 1);
        state.SetPhaseProgress(1);
    }
    catch (...)
    {
        PreserveFailedRootIndexStaging(bind, staging_root, staging, state.snapshot_id);
        throw;
    }
}

RootIndexBuildOptions RootIndexCoordinator::ConfigureRuntime(ClientContext& context, BuildIndexBindData& bind,
                                                             BuildIndexGlobalState& state,
                                                             const std::vector<std::string>& files) const
{
    const auto runtime = RootRuntimeSettings::From(context);
    if (!bind.has_index_threads)
    {
        bind.index_threads =
            static_cast<uint32_t>(std::min<idx_t>(runtime.threads, std::numeric_limits<uint32_t>::max()));
    }
    if (!bind.has_max_in_flight_files)
    {
        bind.max_in_flight_files =
            static_cast<uint32_t>(std::min<idx_t>(runtime.max_in_flight_files, std::numeric_limits<uint32_t>::max()));
    }
    if (!bind.has_memory_budget_bytes)
    {
        bind.memory_budget_bytes = runtime.available_memory_bytes;
    }
    if (!bind.has_estimated_worker_bytes)
    {
        bind.estimated_worker_bytes = runtime.estimated_worker_bytes;
    }
    if (!bind.has_bloom_bytes)
    {
        bind.bloom_bytes = runtime.bloom_bytes;
    }
    RootIndexBuildOptions options;
    options.tree_name = bind.tree_name;
    options.logical_paths = bind.logical_paths;
    options.bloom_bytes = bind.bloom_bytes;
    options.bloom_false_positive_rate = bind.bloom_false_positive_rate;
    options.root_access = bind.root_access;
    options.root_access.operation = "index";
    if (state.manifest_fingerprint.empty())
    {
        state.manifest_fingerprint = ManifestFingerprint(files);
    }
    if (state.dictionary_fingerprint.empty())
    {
        state.dictionary_fingerprint = FileContentFingerprint(bind.dictionary);
    }
    return options;
}

std::string RootIndexCoordinator::DatasetId(const BuildIndexBindData& bind, const std::vector<std::string>& files) const
{
    const auto root_class = ParsePath(bind.logical_paths.front()).root_class;
    uint64_t hash = FNV1a64(root_class, FNV1a64(bind.tree_name));
    for (const auto& file : files)
    {
        hash = FNV1a64(file, hash);
    }
    return Hex64(hash);
}

idx_t RootIndexCoordinator::WorkerCount(ClientContext& context, BuildIndexBindData& bind, BuildIndexGlobalState& state,
                                            idx_t file_count) const
{
    const auto runtime = RootRuntimeSettings::From(context);
    state.requested_threads = bind.index_threads;
    const auto result = runtime.ResolveWorkers("index", file_count, bind.index_threads, bind.max_in_flight_files,
                                               bind.memory_budget_bytes, bind.estimated_worker_bytes);
    state.effective_threads = static_cast<uint32_t>(result);
    if (!bind.has_metadata_flush_bytes)
    {
        const auto per_worker =
            bind.memory_budget_bytes
                ? bind.memory_budget_bytes / std::max<uint64_t>(1, static_cast<uint64_t>(result) * 8ULL)
                : 128ULL * 1024ULL * 1024ULL;
        bind.metadata_flush_bytes =
            std::clamp<uint64_t>(per_worker, 16ULL * 1024ULL * 1024ULL, 256ULL * 1024ULL * 1024ULL);
    }
    return result;
}

std::vector<RootIndexFilePlan> RootIndexCoordinator::InspectFiles(ClientContext& context,
                                                                  const RootIndexBuildOptions& options,
                                                                  const std::vector<std::string>& files,
                                                                  idx_t thread_count, const BuildIndexBindData& bind,
                                                                  BuildIndexGlobalState& state,
                                                                  const fs::path& failure_directory,
                                                                  const RootIndexReconciliation& reconciliation) const
{
    std::vector<RootIndexFilePlan> plans(files.size());
    std::atomic<idx_t> next{0};
    std::vector<std::thread> workers;
    workers.reserve(thread_count);
    for (idx_t worker = 0; worker < thread_count; ++worker)
    {
        workers.emplace_back(
            [&]()
            {
                while (!context.IsInterrupted())
                {
                    const auto index = next.fetch_add(1);
                    if (index >= files.size())
                    {
                        break;
                    }
                    plans[index] = reconciliation.Inspect(options, index);
                    state.inspected_files.fetch_add(1, std::memory_order_relaxed);
                    if (state.log_progress)
                    {
                        state.ReportProgress();
                    }
                }
            });
    }
    for (auto& worker : workers)
    {
        worker.join();
    }
    context.InterruptCheck();
    uint64_t event_base = 0;
    state.statuses.resize(files.size());
    bool failed = false;
    for (idx_t index = 0; index < plans.size(); ++index)
    {
        plans[index].event_base = event_base;
        if (plans[index].entries > std::numeric_limits<uint64_t>::max() - event_base)
        {
            throw IOException("ROOT global event offset overflow");
        }
        event_base += plans[index].entries;
        if (plans[index].error.empty())
        {
            continue;
        }
        failed = true;
        state.statuses[index].file_path = plans[index].path;
        state.statuses[index].entries = plans[index].entries;
        state.statuses[index].status = "ERROR";
        state.statuses[index].message = plans[index].error;
    }
    if (failed && !bind.allow_partial)
    {
        WriteFailureReport(failure_directory, state.snapshot_id, state.statuses);
        throw IOException("ROOT index preflight failed; see failed-" + state.snapshot_id + ".csv");
    }
    return plans;
}

void RootIndexCoordinator::BuildFiles(ClientContext& context, const RootIndexBuildOptions& options,
                                      const std::string& dataset_id, const fs::path& staging,
                                      const std::vector<RootIndexFilePlan>& plans, idx_t thread_count,
                                      const BuildIndexBindData& bind, BuildIndexGlobalState& state) const
{
    std::atomic<idx_t> next{0};
    const auto worker_base = NextRootIndexCheckpointWorkerId(staging / "parts");
    std::vector<std::thread> workers;
    workers.reserve(thread_count);
    for (idx_t worker = 0; worker < thread_count; ++worker)
    {
        workers.emplace_back(
            [&, worker]()
            {
                const bool timing_enabled = RootDiagnosticEnabled("ROOT4DUCKDB_INDEX_TIMING");
                const auto tid = timing_enabled ? RootDiagnosticTid() : 0;
                const auto wall_started = std::chrono::steady_clock::now();
                const auto cpu_started = timing_enabled ? RootDiagnosticThreadCpuSeconds() : 0;
                RootDiagnosticStage build_time, append_time, finish_time;
                if (timing_enabled)
                {
                    std::fprintf(stderr, "[ROOT4DUCKDB][INDEX_TIMING] tid=%llu worker=%llu phase=start\n",
                                 static_cast<unsigned long long>(tid), static_cast<unsigned long long>(worker));
                }
                std::vector<idx_t> staged_indices;
                std::set<std::string> written_columns;
                bool writer_failed = false;
                std::string writer_error;
                std::unique_ptr<RootIndexMetadataWriter> writer;
                try
                {
                    writer = std::make_unique<RootIndexMetadataWriter>(*context.db, (staging / "parts").string(),
                                                                       worker_base + worker, bind.metadata_flush_bytes);
                }
                catch (const std::exception& exception)
                {
                    writer_failed = true;
                    writer_error = exception.what();
                }
                catch (...)
                {
                    writer_failed = true;
                    writer_error = "unknown typed Parquet writer initialization failure";
                }
                while (!writer_failed && !context.IsInterrupted())
                {
                    const auto index = next.fetch_add(1);
                    if (index >= plans.size())
                    {
                        break;
                    }
                    if (!plans[index].error.empty() || state.statuses[index].status == "OK")
                    {
                        continue;
                    }
                    try
                    {
                        RootFileIndexMetadata metadata;
                        auto next_written_columns = written_columns;
                        auto status = [&]()
                        {
                            RootDiagnosticScope timing(timing_enabled ? &build_time : nullptr);
                            auto subset = options;
                            subset.logical_paths = plans[index].paths_to_index;
                            return RootIndexFileBuilder(subset, dataset_id, state.snapshot_id)
                                .Build(context, plans[index], metadata, next_written_columns);
                        }();
                        if (status.status == "OK")
                        {
                            {
                                RootDiagnosticScope timing(timing_enabled ? &append_time : nullptr);
                                writer->Append(metadata, status.file_path, status.file_id, status.schema_id,
                                               status.entries, status.flattened_values, status.baskets);
                            }
                            written_columns = std::move(next_written_columns);
                            staged_indices.push_back(index);
                        }
                        state.statuses[index] = std::move(status);
                        if (state.statuses[index].status == "OK")
                        {
                            state.indexed_files.fetch_add(1, std::memory_order_relaxed);
                            if (state.log_progress)
                            {
                                state.ReportProgress();
                            }
                        }
                    }
                    catch (const InterruptException&)
                    {
                        break;
                    }
                    catch (const std::exception& exception)
                    {
                        state.statuses[index].file_path = plans[index].path;
                        state.statuses[index].entries = plans[index].entries;
                        state.statuses[index].status = "ERROR";
                        state.statuses[index].message = std::string("typed Parquet writer failed: ") + exception.what();
                        writer_failed = true;
                        writer_error = exception.what();
                    }
                    catch (...)
                    {
                        state.statuses[index].file_path = plans[index].path;
                        state.statuses[index].entries = plans[index].entries;
                        state.statuses[index].status = "ERROR";
                        state.statuses[index].message = "unknown typed Parquet writer failure";
                        writer_failed = true;
                        writer_error = "unknown failure";
                    }
                }
                if (!writer_failed)
                {
                    try
                    {
                        RootDiagnosticScope timing(timing_enabled ? &finish_time : nullptr);
                        writer->Finish();
                    }
                    catch (const std::exception& exception)
                    {
                        writer_failed = true;
                        writer_error = exception.what();
                    }
                }
                if (timing_enabled)
                {
                    const auto wall =
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_started).count();
                    const auto cpu = RootDiagnosticThreadCpuSeconds() - cpu_started;
                    std::fprintf(stderr,
                                 "[ROOT4DUCKDB][INDEX_TIMING] tid=%llu worker=%llu phase=summary "
                                 "wall_s=%.3f cpu_s=%.3f "
                                 "build_calls=%llu build_wall_s=%.3f build_cpu_s=%.3f append_calls=%llu "
                                 "append_wall_s=%.3f append_cpu_s=%.3f "
                                 "finish_wall_s=%.3f finish_cpu_s=%.3f status=%s\n",
                                 static_cast<unsigned long long>(tid), static_cast<unsigned long long>(worker),
                                 wall, cpu,
                                 static_cast<unsigned long long>(build_time.calls), build_time.wall_seconds,
                                 build_time.cpu_seconds, static_cast<unsigned long long>(append_time.calls),
                                 append_time.wall_seconds, append_time.cpu_seconds, finish_time.wall_seconds,
                                 finish_time.cpu_seconds, writer_failed ? "ERROR" : "OK");
                }
                if (!writer_failed)
                {
                    return;
                }
                // Completed segment directories are crash-safe checkpoints.
                // Never discard them on a later writer/worker failure.
                for (const auto index : staged_indices)
                {
                    state.statuses[index].status = "ERROR";
                    state.statuses[index].message = "worker Parquet batch discarded: " + writer_error;
                }
            });
    }
    for (auto& worker : workers)
    {
        worker.join();
    }
    context.InterruptCheck();
}

void RootIndexCoordinator::ValidateBuild(const BuildIndexBindData& bind, const fs::path& failure_directory,
                                         BuildIndexGlobalState& state) const
{
    bool failed = false;
    idx_t success_count = 0;
    for (const auto& status : state.statuses)
    {
        failed |= status.status != "OK";
        if (status.status == "OK")
        {
            ++success_count;
        }
    }
    if (success_count == 0)
    {
        WriteFailureReport(failure_directory, state.snapshot_id, state.statuses);
        throw IOException("No ROOT file was indexed successfully; see failed-" + state.snapshot_id + ".csv");
    }
    if (failed && !bind.allow_partial)
    {
        WriteFailureReport(failure_directory, state.snapshot_id, state.statuses);
        throw IOException("ROOT indexing failed; see failed-" + state.snapshot_id + ".csv");
    }
}

} // namespace duckdb::rootlake
