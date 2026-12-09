#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/index/root_index_builder.hpp"

#include "root4duckdb/index/root_index_path_plan.hpp"
#include "root4duckdb/reader/root_branch_projection.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"
#include "root4duckdb/core/root_lake_common.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/core/root_file_opener.hpp"
#include "root4duckdb/reader/root_path_reader.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_physical_basket.hpp"
#include "root4duckdb/serialized/root_serialized_basket_cache.hpp"
#include "root4duckdb/core/root_headers.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>
#include <memory>
#include <set>
#include "root4duckdb/core/root_file_metadata.hpp"
#include <unordered_map>
#include <utility>

namespace duckdb::rootlake
{

RootIndexFilePlan InspectRootIndexFile(const RootIndexBuildOptions& options, const std::string& path)
{
    RootIndexFilePlan plan;
    plan.path = path;
    try
    {
        plan.identity = ReadRootSourceIdentity(path);
        if (!plan.identity.available && path.find("://") == std::string::npos)
        {
            throw IOException("Cannot identify ROOT source before index build: " + path);
        }
        auto opened = OpenRootFile(path);
        if (!opened)
        {
            throw IOException("Failed to open ROOT file: " + path + ": " + opened.error);
        }
        auto file = std::move(opened.file);
        auto* tree = ResolveRootPath(*file, options.logical_paths.front(), options.tree_name).tree;
        const auto entries = tree->GetEntries();
        if (entries < 0 || ReadRootSourceIdentity(path) != plan.identity)
        {
            throw IOException("ROOT source changed during index preflight: " + path);
        }
        plan.entries = static_cast<uint64_t>(entries);
    }
    catch (const std::exception& exception)
    {
        plan.error = exception.what();
    }
    return plan;
}

RootIndexFileBuilder::RootIndexFileBuilder(const RootIndexBuildOptions& options_p, std::string dataset_id_p,
                                           std::string snapshot_id_p)
    : options(options_p), dataset_id(std::move(dataset_id_p)), snapshot_id(std::move(snapshot_id_p))
{
}

RootIndexBuildStatus RootIndexFileBuilder::Build(ClientContext& context, const RootIndexFilePlan& plan,
                                                 RootFileIndexMetadata& metadata,
                                                 std::set<std::string>& written_columns) const
{
    const auto& root_path = plan.path;
    const auto event_base = plan.event_base;
    RootIndexBuildStatus status;
    status.file_path = root_path;
    const bool detail_timing = RootDiagnosticEnabled("ROOT4DUCKDB_INDEX_DETAIL_TIMING");
    const auto wall_started = std::chrono::steady_clock::now();
    const auto cpu_started = detail_timing ? RootDiagnosticThreadCpuSeconds() : 0;
    RootDiagnosticStage scan_timing, basket_timing, statistics_timing;
    uint64_t prefetch_baskets = 0, prefetch_bytes = 0;
    uint64_t shared_basket_loads = 0;
    try
    {
        if (ReadRootSourceIdentity(root_path) != plan.identity)
        {
            throw IOException("ROOT source changed after index preflight: " + root_path);
        }
        auto opened = OpenRootFile(root_path);
        if (!opened)
        {
            throw IOException("Failed to open ROOT file: " + root_path + ": " + opened.error);
        }
        auto file = std::move(opened.file);
        const auto first = ResolveRootPath(*file, options.logical_paths.front(), options.tree_name);
        RootObjectReader object_reader;
        if (first.root_class)
        {
            object_reader.Bind(*file, options.tree_name, first.path.root_class,
                               options.root_access.dictionary_cleanup_mode);
        }
        auto* tree = first.tree;
        const auto entries = tree->GetEntries();
        if (entries < 0 || static_cast<uint64_t>(entries) != plan.entries)
        {
            throw IOException("ROOT source entry count changed after index preflight: " + root_path);
        }
        const uint64_t total_entries = static_cast<uint64_t>(entries);
        status.entries = total_entries;
        const uint64_t file_size = plan.identity.size;
        const int64_t mtime_ns = plan.identity.mtime_ns;
        const auto file_id = FileId(root_path, file_size, mtime_ns);
        status.file_id = file_id;
        std::vector<RootIndexPathPlan> paths;
        paths.reserve(options.logical_paths.size());
        for (const auto& logical_path : options.logical_paths)
        {
            paths.push_back(PrepareRootIndexPath(options, *file, total_entries, logical_path));
        }
        std::vector<TBranch*> projected_branches;
        bool projection_safe = true;
        for (const auto& path : paths)
        {
            projected_branches.push_back(path.reader.PhysicalBranch());
            projection_safe = projection_safe && path.reader.PhysicalMode() == "ancestor";
        }
        const bool async_prefetch = SupportsRootAsyncPrefetch(file.get());
        const uint64_t tree_cache_bytes = async_prefetch ? 0 : options.root_access.tree_cache_bytes;
        const auto projection =
            projection_safe ? ApplyBranchProjection(tree, projected_branches, tree_cache_bytes)
                            : BranchProjectionResult{};
        if (!projection.applied)
        {
            EnableAllBranches(tree, tree_cache_bytes);
        }
        std::unique_ptr<RootIoDiagnostic> root_io;
        if (RootDiagnosticEnabled("ROOT4DUCKDB_ROOT_IO_TIMING"))
        {
            root_io = std::make_unique<RootIoDiagnostic>("index", tree, root_path);
        }
        uint64_t serialized_path_count = 0;
        uint64_t fallback_path_count = 0;
        // Share physical decompression for sibling paths on the same ROOT branch.
        // Cache lifetime is limited to this worker and this ROOT file.
        std::unordered_map<TBranch*, std::shared_ptr<SerializedBasketCache>> physical_caches;
        for (auto& path : paths)
        {
            if (path.reader.SerializedPlan().Supported() && options.root_access.reader_mode != RootReaderMode::OBJECT)
            {
                path.reader.AttachSharedBasketCache(physical_caches);
            }
            auto reader_options = options.root_access;
            reader_options.tree_cache_bytes = tree_cache_bytes;
            const auto started = path.reader.StartSerialized(std::move(reader_options));
            if (started.SerializedActive())
            {
                ++serialized_path_count;
            }
            if (started.FallbackActivated())
            {
                ++fallback_path_count;
            }
        }
        RootBasketPrefetchQueue prefetch(file.get(), tree);
        prefetch.StartEntries(0, total_entries, projected_branches);
        std::vector<RootNumericBuffer> path_values(paths.size());
        std::vector<int32_t> indices;
        RootEntryReader object_entry(object_reader);
        {
            RootDiagnosticScope timing(detail_timing ? &scan_timing : nullptr);
            for (uint64_t entry = 0; entry < total_entries; ++entry)
            {
                if (entry % STANDARD_VECTOR_SIZE == 0 && context.IsInterrupted())
                {
                    throw InterruptException();
                }
                prefetch.AdvanceEntry(entry);
                object_entry.Begin(entry);
                for (size_t path_index = 0; path_index < paths.size(); ++path_index)
                {
                    auto& path = paths[path_index];
                    auto& values = path_values[path_index];
                    while (path.active_basket < path.baskets.size() &&
                           entry >= path.baskets[path.active_basket].entry_end)
                    {
                        ++path.active_basket;
                    }
                    if (path.active_basket >= path.baskets.size())
                    {
                        continue;
                    }
                    auto& basket = path.baskets[path.active_basket];
                    if (entry < basket.entry_begin || entry >= basket.entry_end)
                    {
                        continue;
                    }
                    values.clear();
                    indices.clear();
                    const auto started =
                        path.reader.BeginNumericEntry(entry, &object_entry, 0, values, indices, {false});
                    if (started.fallback_activated)
                    {
                        ++fallback_path_count;
                    }
                    SerializedBasketInfo basket_info;
                    if (path.reader.CurrentBasketInfo(basket_info))
                    {
                        ApplyRootIndexSerializedBasketMetadata(basket, basket_info);
                    }
                    if (started.route == RootNumericEntryRoute::NONE)
                    {
                        ++basket.null_count;
                        continue;
                    }
                    if (started.route == RootNumericEntryRoute::SERIALIZED_VALUES)
                    {
                        RootDiagnosticScope statistics_scope(detail_timing ? &statistics_timing : nullptr);
                        basket.Add(values, path.statistics_double_safe);
                    }
                    else
                    {
                        while (path.reader.ReadNumericPage(STANDARD_VECTOR_SIZE, values, indices, {false}) !=
                               RootNumericPageSource::NONE)
                        {
                            RootDiagnosticScope statistics_scope(detail_timing ? &statistics_timing : nullptr);
                            basket.Add(values, path.statistics_double_safe);
                        }
                        path.reader.EndNumericPage();
                    }
                }
            }
        }
        for (auto& path : paths)
        {
            for (auto& basket : path.baskets)
            {
                if (basket.key_length && basket.uncompressed_size)
                {
                    continue;
                }
                auto* physical_branch = path.reader.PhysicalBranch();
                if (options.root_access.reader_mode != RootReaderMode::OBJECT &&
                    path.reader.SerializedPlan().Supported())
                {
                    RootPhysicalBasket physical;
                    std::string reason;
                    if (!physical.Inspect(physical_branch, static_cast<int>(basket.basket_id), reason))
                    {
                        throw IOException("Failed to inspect serialized basket: " + reason);
                    }
                    basket.key_length = physical.Info().key_length;
                    basket.uncompressed_size = physical.Info().uncompressed_size;
                    basket.compressed_size = physical.Info().compressed_size;
                    basket.physical_offset = physical.Info().physical_offset;
                }
                else
                {
                    ApplyRootIndexRootBasketMetadata(
                        basket, physical_branch->GetBasket(static_cast<int>(basket.basket_id)));
                    physical_branch->DropBaskets();
                }
            }
        }
        std::vector<std::string> schema_ids;
        for (auto& path : paths)
        {
            schema_ids.push_back(path.schema_id);
            if (written_columns.insert(path.column_id).second)
            {
                WriteRootIndexSchemaRows(metadata, path.schema_id, path.column_id, path.logical_path,
                                         path.reader.Path(), path.reader.Levels());
            }
            uint64_t flat_value_begin = 0;
            uint64_t total_values = 0;
            uint64_t file_null_count = 0;
            uint64_t file_nan_count = 0;
            uint64_t file_pos_inf_count = 0;
            uint64_t file_neg_inf_count = 0;
            uint64_t actual_baskets = 0;
            uint64_t file_finite_count = 0;
            double file_min = std::numeric_limits<double>::infinity();
            double file_max = -std::numeric_limits<double>::infinity();
            for (auto& basket : path.baskets)
            {
                const bool has_minmax = basket.finite_count > 0;
                if (has_minmax)
                {
                    file_min = std::min(file_min, basket.min_value);
                    file_max = std::max(file_max, basket.max_value);
                    file_finite_count += basket.finite_count;
                }
                RootBasketMetadataRow row;
                row.index_version = ROOT_LAKE_INDEX_VERSION;
                row.snapshot_id = snapshot_id;
                row.file_id = file_id;
                row.column_id = path.column_id;
                row.basket_id = basket.basket_id;
                row.basket_branch_name = path.reader.PhysicalBranch()->GetName();
                row.basket_branch_mode = path.reader.PhysicalMode();
                row.entry_begin = basket.entry_begin;
                row.entry_end = basket.entry_end;
                row.event_base = event_base;
                row.flat_value_begin = flat_value_begin;
                row.value_count = basket.value_count;
                row.physical_offset = basket.physical_offset;
                row.key_length = basket.key_length;
                row.compressed_size = basket.compressed_size;
                row.uncompressed_size = basket.uncompressed_size;
                row.compression = static_cast<uint32_t>(file->GetCompressionAlgorithm());
                row.has_minmax = has_minmax;
                row.min_value = basket.min_value;
                row.max_value = basket.max_value;
                row.null_count = basket.null_count;
                row.nan_count = basket.nan_count;
                row.pos_inf_count = basket.pos_inf_count;
                row.neg_inf_count = basket.neg_inf_count;
                row.bloom_filter = path.statistics_double_safe ? basket.bloom.SerializeAndRelease() : std::string{};
                row.section_map = std::move(basket.section_map);
                metadata.baskets.push_back(std::move(row));
                flat_value_begin += basket.value_count;
                total_values += basket.value_count;
                file_null_count += basket.null_count;
                file_nan_count += basket.nan_count;
                file_pos_inf_count += basket.pos_inf_count;
                file_neg_inf_count += basket.neg_inf_count;
                ++actual_baskets;
            }
            RootFileMetadataRow file_row;
            file_row.index_version = ROOT_LAKE_INDEX_VERSION;
            file_row.dataset_id = dataset_id;
            file_row.snapshot_id = snapshot_id;
            file_row.file_id = file_id;
            file_row.root_uri = root_path;
            file_row.tree_name = tree->GetName();
            file_row.schema_id = path.schema_id;
            file_row.column_id = path.column_id;
            file_row.event_base = event_base;
            file_row.total_entries = total_entries;
            file_row.file_size = file_size;
            file_row.mtime_ns = mtime_ns;
            file_row.has_minmax = file_finite_count != 0;
            file_row.min_value = file_min;
            file_row.max_value = file_max;
            file_row.value_count = total_values;
            file_row.null_count = file_null_count;
            file_row.nan_count = file_nan_count;
            file_row.pos_inf_count = file_pos_inf_count;
            file_row.neg_inf_count = file_neg_inf_count;
            file_row.basket_count = actual_baskets;
            metadata.files.push_back(std::move(file_row));
            status.flattened_values += total_values;
            status.baskets += actual_baskets;
        }
        prefetch_baskets = prefetch.PrefetchedBaskets();
        prefetch_bytes = prefetch.PrefetchedBytes();
        if (ReadRootSourceIdentity(root_path) != plan.identity)
        {
            throw IOException("ROOT source changed during index construction: " + root_path);
        }
        status.schema_id = JoinStrings(schema_ids, ",");
        status.status = "OK";
        for (const auto& [branch, cache] : physical_caches)
        {
            (void)branch;
            shared_basket_loads += cache->LoadedBaskets();
            if (detail_timing)
            {
                const auto& measured = cache->BasketLoadTiming();
                basket_timing.wall_seconds += measured.wall_seconds;
                basket_timing.cpu_seconds += measured.cpu_seconds;
                basket_timing.calls += measured.calls;
            }
        }
        status.message = "indexed " + std::to_string(paths.size()) +
                         " logical paths; serialized=" + std::to_string(serialized_path_count) +
                         ", object_fallback=" + std::to_string(fallback_path_count) +
                         ", object_reads=" + std::to_string(object_entry.LoadCount()) +
                         ", shared_basket_loads=" + std::to_string(shared_basket_loads);
    }
    catch (const InterruptException&)
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        status.status = "ERROR";
        status.message = exception.what();
    }
    if (detail_timing)
    {
        const auto wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_started).count();
        const auto cpu = RootDiagnosticThreadCpuSeconds() - cpu_started;
        std::fprintf(stderr, "[ROOT4DUCKDB][INDEX_DETAIL] tid=%llu file_id=%s entries=%llu paths=%zu "
                     "wall_s=%.3f cpu_s=%.3f scan_wall_s=%.3f scan_cpu_s=%.3f "
                     "statistics_wall_s=%.3f statistics_cpu_s=%.3f "
                     "basket_loads=%llu basket_wall_s=%.3f basket_cpu_s=%.3f "
                     "prefetch_baskets=%llu prefetch_bytes=%llu status=%s\n",
                     static_cast<unsigned long long>(RootDiagnosticTid()), status.file_id.c_str(),
                     static_cast<unsigned long long>(status.entries), options.logical_paths.size(), wall, cpu,
                     scan_timing.wall_seconds, scan_timing.cpu_seconds,
                     statistics_timing.wall_seconds, statistics_timing.cpu_seconds,
                     static_cast<unsigned long long>(basket_timing.calls), basket_timing.wall_seconds,
                     basket_timing.cpu_seconds, static_cast<unsigned long long>(prefetch_baskets),
                     static_cast<unsigned long long>(prefetch_bytes), status.status.c_str());
    }
    return status;
}

} // namespace duckdb::rootlake
