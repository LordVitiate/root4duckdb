#include "root4duckdb/direct/root_scan_file_manager.hpp"
#include "root4duckdb/direct/root_scan_entry.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_branch_projection.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"
#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/core/root_io_diagnostic.hpp"
#include "root4duckdb/core/root_lake_common.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <set>
#include <sstream>
#include <utility>

namespace duckdb::rootlake::direct
{

void RootScanFileManager::Open(const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                               RootScanLocalState& target, const std::string& file_path, bool synchronize_open) const
{
    const RootDebugOperationScope debug_operation("RootScanInitLocal");
    RootDebug("INIT_LOCAL.BEGIN", "root_path=" + file_path + " tree=" + bind_data.tree_name +
                                      " columns=" + std::to_string(bind_data.columns.size()));
    auto* local_state = &target;
    static const std::vector<EntryInterval> empty_selection;
    const auto selected = bind_data.entry_selection.find(file_path);
    local_state->selected_entries = !bind_data.entry_selection_active ? nullptr :
        selected == bind_data.entry_selection.end() ? &empty_selection : &selected->second;
    const bool sparse = local_state->selected_entries || gstate.entry_intervals.has_value();
    local_state->root_io.reset();
    local_state->basket_prefetch.reset();
    local_state->prefetch_branches.clear();
    local_state->prefetch_started = false;
    auto* open_mutex = synchronize_open ? &gstate.coordination_mutex : nullptr;
    const uint64_t cache_entry_begin = gstate.entry_lower;
    const uint64_t cache_entry_end =
        gstate.entry_upper == std::numeric_limits<uint64_t>::max() ? gstate.entry_upper : gstate.entry_upper + 1;
    if (bind_data.IsPrimitiveTreeMode())
    {
        const auto open_result = local_state->root_file.Open(file_path, bind_data.tree_name, open_mutex);
        if (gstate.file_scheduler)
        {
            gstate.file_scheduler->RecordOpen(local_state->file_task, open_result.attempts, open_result.elapsed_us);
        }
        auto* tree = local_state->root_file.GetTTree();
        if (!tree)
        {
            throw IOException("ROOT schema mismatch in " + file_path + ": primitive TTree '" + bind_data.tree_name +
                              "' is absent");
        }
        local_state->primitive_tree_branches.assign(bind_data.columns.size(), nullptr);
        local_state->primitive_tree_leaves.assign(bind_data.columns.size(), nullptr);
        local_state->primitive_tree_requires_read = false;
        std::set<idx_t> required_columns;
        for (const auto column : gstate.scan_column_ids)
        {
            if (column != COLUMN_IDENTIFIER_ROW_ID && column < bind_data.columns.size())
            {
                required_columns.insert(column);
            }
        }
        for (const auto column : gstate.output_column_ids)
        {
            if (column != COLUMN_IDENTIFIER_ROW_ID && column < bind_data.columns.size())
            {
                required_columns.insert(column);
            }
        }
        std::vector<TBranch*> relation_branches;
        for (idx_t column_index = 0; column_index < bind_data.columns.size(); ++column_index)
        {
            const auto& column = bind_data.columns[column_index];
            if (column.primitive_branch_name.empty())
            {
                continue;
            }
            auto* branch = tree->GetBranch(column.primitive_branch_name.c_str());
            auto* leaf = branch ? branch->GetLeaf(branch->GetName()) : nullptr;
            if (!leaf || dynamic_cast<TBranchElement*>(branch) || leaf->GetLeafCount() ||
                std::string(leaf->GetTypeName()) != column.root_type ||
                (dynamic_cast<TLeafC*>(leaf) != nullptr) != column.is_string ||
                (!column.is_string && leaf->GetLenStatic() != 1))
            {
                throw IOException("ROOT schema mismatch in " + file_path + ": primitive branch '" +
                                  column.primitive_branch_name + "' is absent or has changed type");
            }
            relation_branches.push_back(branch);
            if (required_columns.count(column_index))
            {
                local_state->primitive_tree_branches[column_index] = branch;
                local_state->primitive_tree_leaves[column_index] = leaf;
            }
        }
        const auto entries = rootlake::PhysicalScalarBranchEntries(relation_branches);
        if (!gstate.file_scheduler && entries != bind_data.total_rows)
        {
            throw IOException("ROOT physical scalar entry count changed after binding: " + file_path);
        }
        std::vector<TBranch*> projected_branches;
        for (const auto column_index : required_columns)
        {
            if (column_index == 0 || column_index == bind_data.source_id_column ||
                column_index == bind_data.source_path_column)
            {
                continue;
            }
            const auto& column = bind_data.columns[column_index];
            if (column.primitive_branch_name.empty())
            {
                continue;
            }
            projected_branches.push_back(local_state->primitive_tree_branches[column_index]);
        }
        if (projected_branches.empty())
        {
            tree->SetBranchStatus("*", 0);
        }
        else
        {
            const bool planned_prefetch = rootlake::RootBasketPrefetchQueue::Supports(
                local_state->root_file.GetTFile(), sparse);
            const auto cache_bytes = planned_prefetch || sparse ? 0 : bind_data.root_access.tree_cache_bytes;
            const auto projection = rootlake::ApplyBranchProjection(
                tree, projected_branches, cache_bytes, cache_entry_begin, cache_entry_end);
            if (!projection.applied)
            {
                rootlake::EnableAllBranches(tree, cache_bytes);
            }
            local_state->prefetch_branches = projected_branches;
            local_state->basket_prefetch = std::make_unique<rootlake::RootBasketPrefetchQueue>(
                local_state->root_file.GetTFile(), tree, sparse);
            local_state->primitive_tree_requires_read = true;
        }
        RootDebug("PRIMITIVE_TREE.PROJECTION",
                  "file=" + file_path + " projected_branches=" + std::to_string(projected_branches.size()));
        if (gstate.file_scheduler)
        {
            local_state->local_current_row =
                gstate.entry_range_impossible ? entries : std::min(entries, gstate.entry_lower);
            local_state->progress_reported_row = local_state->local_current_row;
            local_state->local_end_row = entries;
            if (gstate.entry_upper != std::numeric_limits<uint64_t>::max())
            {
                local_state->local_end_row = std::min(entries, gstate.entry_upper + 1);
            }
            local_state->file_active = true;
            std::ostringstream fingerprint;
            fingerprint << "primitive-tree:" << bind_data.tree_name;
            for (const auto& column : bind_data.columns)
            {
                if (!column.primitive_branch_name.empty())
                {
                    fingerprint << "|" << column.primitive_branch_name << ":" << column.root_type;
                }
            }
            gstate.file_scheduler->ObserveSchema(fingerprint.str());
        }
        if (rootlake::RootDiagnosticEnabled("ROOT4DUCKDB_ROOT_IO_TIMING"))
        {
            local_state->root_io = std::make_unique<rootlake::RootIoDiagnostic>("direct", tree, file_path);
        }
        return;
    }

    const auto open_result = local_state->root_file.Open(file_path, bind_data.tree_name, open_mutex);
    if (gstate.file_scheduler)
    {
        gstate.file_scheduler->RecordOpen(local_state->file_task, open_result.attempts, open_result.elapsed_us);
    }
    auto* file = local_state->root_file.GetTFile();
    if (!file || file->IsZombie())
    {
        throw IOException("Invalid ROOT file: " + file_path);
    }
    if (auto* tree = local_state->root_file.GetTTree())
    {
        std::vector<TBranch*> scalar_branches;
        for (const auto& column : bind_data.columns)
        {
            if (!column.primitive_branch_name.empty())
            {
                scalar_branches.push_back(tree->GetBranch(column.primitive_branch_name.c_str()));
            }
        }
        if (!scalar_branches.empty() &&
            rootlake::PhysicalScalarBranchEntries(scalar_branches) != static_cast<uint64_t>(tree->GetEntries()))
        {
            throw IOException("ROOT physical branch entry count differs from tree; "
                              "scan branch-filled files separately: " + file_path);
        }
    }
    std::set<std::string> unique_root_classes;
    for (const idx_t col_idx : gstate.scan_column_ids)
    {
        if (col_idx == COLUMN_IDENTIFIER_ROW_ID || col_idx >= bind_data.columns.size())
        {
            continue;
        }
        const auto& col = bind_data.columns[col_idx];
        if (!col.root_class_name.empty())
        {
            unique_root_classes.insert(col.root_class_name);
        }
    }
    if (unique_root_classes.empty())
    {
        for (const auto& col : bind_data.columns)
        {
            if (!col.root_class_name.empty())
            {
                unique_root_classes.insert(col.root_class_name);
            }
        }
    }
    for (const auto& root_class_name : unique_root_classes)
    {
        if (dynamic_cast<TTree*>(file->Get(root_class_name.c_str())) &&
            !rootlake::HasSemanticObjectTreePath(*file, root_class_name))
        {
            continue;
        }
        try
        {
            rootlake::RootObjectReader reader;
            reader.Bind(*file, "", root_class_name, bind_data.root_access.dictionary_cleanup_mode);
            local_state->root_readers.try_emplace(root_class_name, std::move(reader));
        }
        catch (const std::exception& exception)
        {
            if (gstate.file_scheduler)
            {
                throw IOException("ROOT schema mismatch in " + file_path + ": " + exception.what());
            }
        }
    }
    local_state->path_readers.clear();
    local_state->path_readers.resize(bind_data.columns.size());
    std::vector<idx_t> serialized_candidates;
    for (const auto col_idx : gstate.scan_column_ids)
    {
        if (col_idx == COLUMN_IDENTIFIER_ROW_ID || col_idx >= bind_data.columns.size())
        {
            continue;
        }
        const auto& col = bind_data.columns[col_idx];
        if (col.is_virtual_index || col.is_string || col.levels.empty() || col.logical_path.empty())
        {
            continue;
        }
        if (std::find(serialized_candidates.begin(), serialized_candidates.end(), col_idx) ==
            serialized_candidates.end())
        {
            serialized_candidates.push_back(col_idx);
        }
    }
    if (serialized_candidates.empty())
    {
        // An index-only projection needs one representative value column to
        // recover the collection shape; decoding every sibling is wasteful.
        for (idx_t col_idx = 0; col_idx < bind_data.columns.size(); ++col_idx)
        {
            const auto& col = bind_data.columns[col_idx];
            if (!col.is_virtual_index && !col.is_string && !col.levels.empty() && !col.logical_path.empty())
            {
                serialized_candidates.push_back(col_idx);
                break;
            }
        }
    }
    std::vector<TBranch*> projected_branches;
    std::unordered_map<TBranch*, std::shared_ptr<rootlake::SerializedBasketCache>> serialized_basket_caches;
    TTree* projection_tree = nullptr;
    bool all_candidates_projectable = !serialized_candidates.empty() &&
        std::all_of(local_state->projected_relation_columns.begin(), local_state->projected_relation_columns.end(),
                    [&](idx_t column_id)
                    {
                        return std::find(serialized_candidates.begin(), serialized_candidates.end(), column_id) !=
                               serialized_candidates.end();
                    });
    local_state->serialized_columns.reserve(serialized_candidates.size());
    for (const auto col_idx : serialized_candidates)
    {
        const auto& col = bind_data.columns[col_idx];
        const auto resolved = rootlake::ResolveRootPath(*file, col.logical_path, bind_data.tree_name);
        RootSerializedColumnState state;
        state.column_id = col_idx;
        auto& path_reader = local_state->path_readers[col_idx];
        if (!projection_tree)
        {
            projection_tree = resolved.tree;
        }
        else if (projection_tree != resolved.tree)
        {
            all_candidates_projectable = false;
        }
        if (resolved.levels.size() != col.levels.size() ||
            rootlake::SchemaFingerprint(resolved.path.root_class, resolved.levels) !=
                rootlake::SchemaFingerprint(col.root_class_name, col.levels))
        {
            throw IOException("ROOT schema mismatch in " + file_path + " for " + col.logical_path);
        }
        path_reader.Resolve(resolved);
        const auto& physical_mode = path_reader.PhysicalMode();
        if (physical_mode == "exact" || physical_mode == "exact_alias")
        {
            gstate.serialized_exact_bindings.fetch_add(1);
        }
        else if (physical_mode == "ancestor" || physical_mode == "ancestor_alias")
        {
            gstate.serialized_ancestor_bindings.fetch_add(1);
        }
        else if (physical_mode == "proxy")
        {
            gstate.serialized_proxy_bindings.fetch_add(1);
        }
        else if (physical_mode == "object")
        {
            gstate.serialized_object_bindings.fetch_add(1);
        }
        path_reader.AttachSharedBasketCache(serialized_basket_caches,
                                            gstate.reader_timing_enabled ? &gstate.reader_basket_load_timing : nullptr);
        if (path_reader.PhysicalMode() == "ancestor")
        {
            projected_branches.push_back(path_reader.PhysicalBranch());
        }
        else
        {
            all_candidates_projectable = false;
        }
        local_state->serialized_columns.emplace_back(std::move(state));
    }
    if (rootlake::RootBasketPrefetchQueue::Supports(file, sparse) && projection_tree)
    {
        for (const auto& state : local_state->serialized_columns)
        {
            auto* branch = local_state->path_readers[state.column_id].PhysicalBranch();
            if (branch && branch->GetTree() == projection_tree)
            {
                local_state->prefetch_branches.push_back(branch);
            }
        }
    }
    const bool planned_prefetch = !local_state->prefetch_branches.empty();
    const auto cache_bytes = planned_prefetch || sparse ? 0 : bind_data.root_access.tree_cache_bytes;
    // Materialize already-resolved object paths once, even when the column
    // cannot use serialized access. Cursor ownership still stays in RootPathReader.
    for (const auto column_id : local_state->projected_relation_columns)
    {
        auto& path_reader = local_state->path_readers[column_id];
        if (path_reader.Levels().empty())
        {
            path_reader.BindObjectPath(bind_data.columns[column_id].levels);
        }
    }
    if (!local_state->serialized_columns.empty())
    {
        const auto projection = all_candidates_projectable
                                    ? rootlake::ApplyBranchProjection(projection_tree, projected_branches,
                                                                      cache_bytes, cache_entry_begin, cache_entry_end)
                                    : rootlake::BranchProjectionResult{};
        if (!projection.applied)
        {
            for (auto& [root_class_name, reader] : local_state->root_readers)
            {
                (void)root_class_name;
                rootlake::EnableAllBranches(reader.Tree(), cache_bytes);
            }
        }
        auto reader_options = bind_data.root_access;
        reader_options.tree_cache_bytes = cache_bytes;
        reader_options.enable_all_branches_on_fallback = true;
        for (auto& state : local_state->serialized_columns)
        {
            local_state->path_readers[state.column_id].StartSerialized(reader_options);
        }
    }
    if (planned_prefetch)
    {
        local_state->basket_prefetch =
            std::make_unique<rootlake::RootBasketPrefetchQueue>(file, projection_tree, sparse);
    }
    for (const auto& col : bind_data.columns)
    {
        if (col.is_virtual_index)
        {
            local_state->has_container_columns = true;
            break;
        }
    }
    if (gstate.file_scheduler)
    {
        uint64_t entries = 0;
        if (auto* tree = local_state->root_file.GetTTree())
        {
            entries = static_cast<uint64_t>(std::max<Long64_t>(0, tree->GetEntries()));
        }
        local_state->local_current_row =
            gstate.entry_range_impossible ? entries : std::min(entries, gstate.entry_lower);
        local_state->progress_reported_row = local_state->local_current_row;
        local_state->local_end_row = entries;
        if (gstate.entry_upper != std::numeric_limits<uint64_t>::max())
        {
            local_state->local_end_row = std::min(entries, gstate.entry_upper + 1);
        }
        local_state->file_active = true;
        std::string fingerprint;
        for (const auto& state : local_state->serialized_columns)
        {
            const auto& column_fingerprint =
                local_state->path_readers[state.column_id].SerializedPlan().schema_fingerprint;
            if (column_fingerprint.empty())
            {
                continue;
            }
            if (!fingerprint.empty())
            {
                fingerprint += '|';
            }
            fingerprint += column_fingerprint;
        }
        if (fingerprint.empty())
        {
            fingerprint = std::string("object:") + bind_data.tree_name;
        }
        gstate.file_scheduler->ObserveSchema(fingerprint);
    }
    if (rootlake::RootDiagnosticEnabled("ROOT4DUCKDB_ROOT_IO_TIMING"))
    {
        local_state->root_io = std::make_unique<rootlake::RootIoDiagnostic>(
            "direct", local_state->root_file.GetTTree(), file_path);
    }
}


void RootScanFileManager::Reset(RootScanGlobalState& gstate, RootScanLocalState& local_state, bool completed) const
{
    if (completed && local_state.file_active && gstate.file_scheduler)
    {
        execution::FlushEntryProgress(gstate, local_state);
        const auto elapsed = std::chrono::steady_clock::now() - local_state.file_started;
        auto* file = local_state.root_file.GetTFile();
        const uint64_t read_calls = file ? static_cast<uint64_t>(std::max<Long64_t>(0, file->GetReadCalls())) : 0;
        const uint64_t read_bytes = file ? static_cast<uint64_t>(std::max<Long64_t>(0, file->GetBytesRead())) : 0;
        gstate.file_scheduler->RecordComplete(
            local_state.file_task,
            static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()), read_calls,
            read_bytes);
    }
    local_state.root_io.reset();
    local_state.basket_prefetch.reset();
    local_state.prefetch_branches.clear();
    local_state.prefetch_started = false;
    local_state.serialized_columns.clear();
    // Release cursor state before the ROOT objects and file they reference.
    local_state.path_readers.clear();
    local_state.cursor_entry_active = false;
    local_state.cursor_has_more = false;
    local_state.numeric_page_column = DConstants::INVALID_INDEX;
    local_state.multi_numeric_page_state_indices.clear();
    local_state.multi_numeric_page_emitted = false;
    local_state.multi_numeric_shape_mismatch = false;
    local_state.cached_results.clear();
    local_state.cached_index_sources.clear();
    local_state.has_cached_entry = false;
    local_state.current_entry = std::numeric_limits<uint64_t>::max();
    local_state.current_elem_idx = 0;
    local_state.root_readers.clear();
    local_state.primitive_tree_branches.clear();
    local_state.primitive_tree_leaves.clear();
    local_state.primitive_tree_requires_read = false;
    local_state.root_file.Close();
    local_state.selected_entries = nullptr;
    local_state.local_current_row = 0;
    local_state.progress_reported_row = 0;
    local_state.local_end_row = 0;
    local_state.has_container_columns = false;
    local_state.file_active = false;
}

bool RootScanFileManager::EnsureReady(const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                                      RootScanLocalState& local_state) const
{
    if (!gstate.file_scheduler)
    {
        throw InternalException("multi-file ROOT scheduler is unavailable");
    }
    while (true)
    {
        if (local_state.file_active &&
            (local_state.has_cached_entry || local_state.local_current_row < local_state.local_end_row))
        {
            return true;
        }
        if (local_state.file_active)
        {
            Reset(gstate, local_state, true);
        }
        rootlake::RootDirectFileTask task;
        if (!gstate.file_scheduler->Claim(task))
        {
            if (gstate.file_scheduler->AllFilesFinished())
            {
                const auto failures = gstate.file_scheduler->FailureSummary();
                if (!failures.empty())
                {
                    throw IOException(failures);
                }
            }
            return false;
        }
        local_state.file_task = std::move(task);
        local_state.file_started = std::chrono::steady_clock::now();
        try
        {
            Open(bind_data, gstate, local_state, local_state.file_task.path, false);
        }
        catch (const rootlake::RootFileUnavailableException& exception)
        {
            gstate.file_scheduler->RecordUnavailable(local_state.file_task, exception.Attempts(),
                                                     exception.ElapsedUs());
            Reset(gstate, local_state, false);
            throw IOException("Required ROOT input is unavailable: " + local_state.file_task.path + ": " +
                              exception.what());
        }
        catch (const std::exception& exception)
        {
            gstate.file_scheduler->RecordFailure(local_state.file_task, exception.what());
            Reset(gstate, local_state, false);
            throw IOException("Required ROOT input failed: " + local_state.file_task.path + ": " + exception.what());
        }
        catch (...)
        {
            gstate.file_scheduler->RecordFailure(local_state.file_task, "unknown ROOT reader error");
            Reset(gstate, local_state, false);
            throw IOException("Required ROOT input failed: " + local_state.file_task.path +
                              ": unknown ROOT reader error");
        }
    }
}

} // namespace duckdb::rootlake::direct
