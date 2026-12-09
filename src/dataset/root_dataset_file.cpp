#include "root4duckdb/dataset/root_dataset_execution.hpp"
#include "root4duckdb/dataset/root_dataset_access_plan.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_local_state.hpp"
#include "root4duckdb/core/root_diagnostic_types.hpp"
#include "root4duckdb/core/root_file_opener.hpp"
#include "root4duckdb/core/root_io_diagnostic.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"
#include "root4duckdb/reader/root_branch_projection.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/serialized/root_serialized_basket_cache.hpp"

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <utility>

namespace duckdb::rootlake::dataset_execution
{

void OpenTaskFile(const DatasetBindData& bind, DatasetGlobalState& global,
                                       DatasetLocalState& local, const RootBasketTask& task)
{
    const auto& file_plan = global.file_plans[task.file_plan_idx];
    if (local.open_uri == file_plan.root_uri && local.open_schema == file_plan.schema_id && local.file)
    {
        global.reused_open_files.fetch_add(1);
        return;
    }
    DatasetTimingScope timing(global.reader_open_timing, global.reader_timing_enabled);
    FlushReadCounters(local, global);
    local.root_io.reset();
    local.path_reader.EndObjectEntry();
    local.path_reader.Reset();
    // Detach all predicate ROOT bindings before the source TFile is released.
    local.predicate_readers.clear();
    local.object_reader.Reset();
    local.planned_prefetch_queue.reset();
    local.prefetch_group_end = 0;
    local.reported_prefetch_planned = 0;
    local.reported_prefetch_baskets = 0;
    local.reported_prefetch_bytes = 0;
    local.reported_serialized_baskets = 0;
    local.reported_serialized_section_reads = 0;
    local.reported_serialized_compressed_bytes = 0;
    local.reported_serialized_entry_bytes = 0;
    local.reported_nested_fixed_direct = 0;
    local.reported_nested_fixed_scratch = 0;
    auto opened = OpenRootFile(file_plan.root_uri);
    global.opened_files.fetch_add(1);
    if (!opened)
    {
        throw IOException("Failed to open ROOT file: " + file_plan.root_uri + ": " + opened.error);
    }
    local.file = std::move(opened.file);
    auto schema_it = bind.schema_lookup.find(file_plan.schema_id);
    if (schema_it == bind.schema_lookup.end())
    {
        throw IOException("Unknown schema_id in task: " + file_plan.schema_id);
    }
    const auto& schema = bind.schemas[schema_it->second];
    const auto resolved = ResolveRootPath(*local.file, bind.logical_path, file_plan.tree_name);
    if (resolved.root_class)
    {
        local.object_reader.Bind(*local.file, file_plan.tree_name, resolved.path.root_class,
                                 bind.root_access.dictionary_cleanup_mode);
    }
    auto* tree = resolved.tree;
    ValidateDatasetAccessPlan(schema, resolved.levels);
    local.predicate_levels.clear();
    local.predicate_levels.reserve(bind.path_predicates.size());
    local.predicate_readers.clear();
    local.predicate_readers.reserve(bind.path_predicates.size());
    for (const auto& predicate : bind.path_predicates)
    {
        const auto predicate_resolved = ResolveRootPath(*local.file, predicate.path, file_plan.tree_name);
        if (predicate_resolved.path.root_class != schema.root_class)
        {
            throw IOException("Predicate path root differs from target path root: " + predicate.path);
        }
        const auto predicate_schema_id =
            SchemaFingerprint(predicate_resolved.path.root_class, predicate_resolved.levels);
        const auto predicate_schema_it = predicate.schema_lookup.find(predicate_schema_id);
        if (predicate_schema_it == predicate.schema_lookup.end())
        {
            throw IOException("ROOT file streamer schema is absent from predicate index for " + predicate.path);
        }
        ValidateDatasetAccessPlan(predicate.schemas[predicate_schema_it->second], predicate_resolved.levels);
        RootPathReader predicate_reader;
        predicate_reader.Resolve(predicate_resolved);
        local.predicate_readers.push_back(std::move(predicate_reader));
        local.predicate_levels.push_back(predicate_resolved.levels);
    }
    local.path_reader.Resolve(resolved);
    // Shared basket bytes for predicate and returned-value projections.
    std::unordered_map<TBranch*, std::shared_ptr<SerializedBasketCache>> caches;
    local.path_reader.AttachSharedBasketCache(caches);
    for (auto& reader : local.predicate_readers)
    {
        reader.AttachSharedBasketCache(caches);
    }
    bool projection_applied = false;
    if (bind.path_predicates.empty() &&
        (local.path_reader.PhysicalMode() == "ancestor" || local.path_reader.PhysicalMode() == "exact"))
    {
        const auto projection =
            ApplyBranchProjection(tree, {local.path_reader.PhysicalBranch()}, local.file_cache_bytes);
        projection_applied = projection.applied;
        if (projection_applied)
        {
            global.projected_files.fetch_add(1);
        }
    }
    if (!projection_applied)
    {
        EnableAllBranches(tree, local.file_cache_bytes);
    }
    auto reader_options = bind.root_access;
    reader_options.tree_cache_bytes = local.file_cache_bytes;
    reader_options.enable_all_branches_on_fallback = true;
    const auto started = local.path_reader.StartSerialized(reader_options);
    const bool requires_selection = std::any_of(bind.path_predicates.begin(), bind.path_predicates.end(),
                                                [](const PathPredicateBinding& predicate)
                                                { return predicate.select_matching_values; });
    if (requires_selection && !started.SerializedActive())
    {
        throw IOException("matching path predicates require a serialized target path: " + bind.logical_path);
    }
    for (size_t i = 0; i < local.predicate_readers.size(); ++i)
    {
        const auto predicate_started = local.predicate_readers[i].StartSerialized(reader_options);
        if (bind.path_predicates[i].select_matching_values && !predicate_started.SerializedActive())
        {
            throw IOException("matching path predicate requires serialized decoding: " +
                              bind.path_predicates[i].path);
        }
    }
    if (started.FallbackActivated())
    {
        global.fallback_files.fetch_add(1);
    }
    const auto runtime_index_depth = local.path_reader.IndexDepth();
    if (runtime_index_depth != bind.index_names.size())
    {
        throw IOException("ROOT container depth differs from the catalog output schema for " + bind.logical_path);
    }
    const bool sparse = local.file_cache_bytes == 0;
    const bool supports_prefetch = RootBasketPrefetchQueue::Supports(local.file.get(), sparse);
    if (bind.path_predicates.empty() && local.path_reader.PhysicalBranch() && supports_prefetch)
    {
        local.planned_prefetch_queue = std::make_unique<RootBasketPrefetchQueue>(local.file.get(), tree, sparse);
    }
    if (RootDiagnosticEnabled("ROOT4DUCKDB_ROOT_IO_TIMING"))
    {
        local.root_io = std::make_unique<RootIoDiagnostic>("dataset", tree, file_plan.root_uri);
    }
    local.open_uri = file_plan.root_uri;
    local.open_schema = file_plan.schema_id;
}

} // namespace duckdb::rootlake::dataset_execution
