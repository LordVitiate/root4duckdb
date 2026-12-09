#include "root4duckdb/dataset/root_file_task_scheduler.hpp"
#include "root4duckdb/reader/root_entry_reader.hpp"
#include "root4duckdb/reader/root_numeric_writer.hpp"
#include "root4duckdb/join/root_join.hpp"
#include "root4duckdb/join/root_join_global_state.hpp"
#include "root4duckdb/join/root_join_local_state.hpp"
#include "root4duckdb/join/root_join_task_planner.hpp"
#include "root4duckdb/dataset/root_dataset_access_plan.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"

#include "root4duckdb/core/root_file_opener.hpp"
#include "root4duckdb/core/root_diagnostics.hpp"
#include "root4duckdb/reader/root_branch_projection.hpp"
#include "root4duckdb/reader/root_branch_resolver.hpp"
#include "root4duckdb/reader/root_basket_prefetch.hpp"
#include "root4duckdb/serialized/root_serialized_basket_cache.hpp"
#include "duckdb/main/profiler/profiling_node.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <set>
#include <utility>

namespace duckdb::rootlake
{
namespace
{

const DatasetBindData& Side(const RootJoinBindData& bind, bool left);
bool NextPair(ClientContext& context, const RootJoinBindData& bind, RootJoinGlobalState& global,
              RootJoinLocalState& local);
void WriteColumn(const RootJoinColumn& column, const DatasetBindData& bind, const RootJoinLocalState& local,
                 idx_t source_row, Vector& output, idx_t output_row);

} // namespace

unique_ptr<GlobalTableFunctionState> RootJoinInit(ClientContext& context, TableFunctionInitInput& input)
{
    auto state = make_uniq<RootJoinGlobalState>();
    const auto& bind = input.bind_data->Cast<RootJoinBindData>();
    join_planning::PlanTasks(context, bind, *state);
    return state;
}

unique_ptr<LocalTableFunctionState> RootJoinInitLocal(ExecutionContext&, TableFunctionInitInput&,
                                                      GlobalTableFunctionState*)
{
    return make_uniq<RootJoinLocalState>();
}

void RootJoinScan(ClientContext& context, TableFunctionInput& input, DataChunk& output)
{
    const auto& bind = input.bind_data->Cast<RootJoinBindData>();
    auto& global = input.global_state->Cast<RootJoinGlobalState>();
    auto& local = input.local_state->Cast<RootJoinLocalState>();
    RootAtomicTimingScope timing(global.reader_scan_timing, global.reader_timing_enabled);
    context.InterruptCheck();
    idx_t count = 0;
    while (count < STANDARD_VECTOR_SIZE && NextPair(context, bind, global, local))
    {
        const auto right_row = local.right_order[local.match_cursor++];
        for (idx_t column = 0; column < bind.columns.size(); ++column)
        {
            const auto& selected = bind.columns[column];
            WriteColumn(selected, Side(bind, selected.left), local,
                        selected.left ? local.matched_left : right_row, output.data[column], count);
        }
        ++count;
    }
    output.SetCardinalityUnsafe(count);
}

void RootJoinMetrics(TableFunctionGetMetricsInput& input)
{
    if (!input.global_state)
    {
        return;
    }
    const auto& global = input.global_state->Cast<RootJoinGlobalState>();
    input.operator_metrics.AddExtraInfo("ROOT joined entry ranges", std::to_string(global.tasks.size()));
    input.operator_metrics.AddExtraInfo("ROOT indexed scan bytes", std::to_string(global.indexed_bytes));
    input.operator_metrics.AddExtraInfo("ROOT join file groups", std::to_string(global.task_groups.size()));
    input.operator_metrics.AddExtraInfo("ROOT join worker limit", std::to_string(global.worker_limit));
    input.operator_metrics.AddExtraInfo("Reader Timing Enabled", global.reader_timing_enabled ? "true" : "false");
    if (global.reader_timing_enabled)
    {
        const auto ms = [](uint64_t ns) { return std::to_string(static_cast<double>(ns) / 1e6); };
        const auto report = [&](const std::string& name, const RootAtomicTimingStage& stage)
        {
            input.operator_metrics.AddExtraInfo(name + " Wall Sum (ms)", ms(stage.wall_ns.load()));
            input.operator_metrics.AddExtraInfo(name + " CPU Sum (ms)", ms(stage.cpu_ns.load()));
        };
        report("Reader Scan", global.reader_scan_timing);
        report("Reader Read/Decode", global.reader_decode_timing);
        report("Reader Join Prepare", global.reader_prepare_timing);
        const auto measured = global.reader_decode_timing.cpu_ns.load() + global.reader_prepare_timing.cpu_ns.load();
        const auto total = global.reader_scan_timing.cpu_ns.load();
        const auto measured_wall = global.reader_decode_timing.wall_ns.load() +
                                   global.reader_prepare_timing.wall_ns.load();
        const auto total_wall = global.reader_scan_timing.wall_ns.load();
        input.operator_metrics.AddExtraInfo("Reader Other/Match/Emit CPU Sum (ms)",
                                            ms(total > measured ? total - measured : 0));
        input.operator_metrics.AddExtraInfo("Reader Other/Match/Emit Wall Sum (ms)",
                                            ms(total_wall > measured_wall ? total_wall - measured_wall : 0));
    }
}

namespace
{

const DatasetBindData& Side(const RootJoinBindData& bind, bool left)
{
    return (left ? bind.left : bind.right)->Cast<DatasetBindData>();
}

void ResetFile(RootJoinLocalState& local)
{
    local.root_io.reset();
    local.basket_prefetch.reset();
    local.left_reader.Reset();
    local.right_reader.Reset();
    local.object_reader.Reset();
    local.file.reset();
    local.current_uri.clear();
    local.left_schema.clear();
    local.right_schema.clear();
    local.source_id.clear();
    local.event_base = 0;
}

void OpenTask(const RootJoinBindData& bind, RootJoinGlobalState& global, RootJoinLocalState& local,
              const RootJoinTask& task)
{
    const auto& left_file = global.left_file_plans[task.left.file_plan_idx];
    const auto& right_file = global.right_file_plans[task.right.file_plan_idx];
    if (left_file.root_uri != right_file.root_uri || left_file.tree_name != right_file.tree_name ||
        left_file.event_base != right_file.event_base)
    {
        throw IOException("ROOT structural join task has inconsistent file identity");
    }
    if (local.file && local.current_uri == left_file.root_uri &&
        local.left_schema == left_file.schema_id && local.right_schema == right_file.schema_id)
    {
        return;
    }
    ResetFile(local);
    auto opened = OpenRootFile(left_file.root_uri);
    if (!opened)
    {
        throw IOException("ROOT structural join cannot open " + left_file.root_uri + ": " + opened.error);
    }
    local.file = std::move(opened.file);
    const auto& a = Side(bind, true);
    const auto& b = Side(bind, false);
    const auto lschema = a.schema_lookup.find(left_file.schema_id);
    const auto rschema = b.schema_lookup.find(right_file.schema_id);
    if (lschema == a.schema_lookup.end() || rschema == b.schema_lookup.end())
    {
        throw IOException("ROOT structural join schema is absent from the committed index");
    }
    const auto lpath = ResolveRootPath(*local.file, a.logical_path, left_file.tree_name);
    const auto rpath = ResolveRootPath(*local.file, b.logical_path, right_file.tree_name);
    if (lpath.tree != rpath.tree || lpath.path.root_class != rpath.path.root_class)
    {
        throw IOException("ROOT structural join paths resolve to different event trees");
    }
    ValidateDatasetAccessPlan(a.schemas[lschema->second], lpath.levels);
    ValidateDatasetAccessPlan(b.schemas[rschema->second], rpath.levels);
    if (lpath.root_class)
    {
        local.object_reader.Bind(*local.file, left_file.tree_name, lpath.path.root_class,
                                 a.root_access.dictionary_cleanup_mode);
    }
    local.left_reader.Resolve(lpath);
    local.right_reader.Resolve(rpath);
    if (local.left_reader.IndexDepth() != a.index_names.size() ||
        local.right_reader.IndexDepth() != b.index_names.size())
    {
        throw IOException("ROOT structural join index depth differs from catalog schema");
    }
    std::unordered_map<TBranch*, std::shared_ptr<SerializedBasketCache>> caches;
    local.left_reader.AttachSharedBasketCache(caches);
    local.right_reader.AttachSharedBasketCache(caches);
    const bool planned_prefetch = SupportsRootAsyncPrefetch(local.file.get()) &&
                                  local.left_reader.PhysicalBranch() && local.right_reader.PhysicalBranch();
    const auto cache_bytes = planned_prefetch ? 0 : local.file_cache_bytes;
    const bool projected = (local.left_reader.PhysicalMode() == "ancestor" ||
                            local.left_reader.PhysicalMode() == "exact") &&
                           (local.right_reader.PhysicalMode() == "ancestor" ||
                            local.right_reader.PhysicalMode() == "exact") &&
                           ApplyBranchProjection(lpath.tree, {local.left_reader.PhysicalBranch(),
                                                              local.right_reader.PhysicalBranch()},
                                                 cache_bytes).applied;
    if (!projected)
    {
        EnableAllBranches(lpath.tree, cache_bytes);
    }
    auto loptions = a.root_access;
    auto roptions = b.root_access;
    loptions.enable_all_branches_on_fallback = true;
    roptions.enable_all_branches_on_fallback = true;
    loptions.tree_cache_bytes = cache_bytes;
    roptions.tree_cache_bytes = cache_bytes;
    local.left_reader.StartSerialized(loptions);
    local.right_reader.StartSerialized(roptions);
    if (planned_prefetch)
    {
        local.basket_prefetch = std::make_unique<RootBasketPrefetchQueue>(local.file.get(), lpath.tree);
    }
    if (RootDiagnosticEnabled("ROOT4DUCKDB_ROOT_IO_TIMING"))
    {
        local.root_io = std::make_unique<RootIoDiagnostic>("join", lpath.tree, left_file.root_uri);
    }
    local.current_uri = left_file.root_uri;
    local.left_schema = left_file.schema_id;
    local.right_schema = right_file.schema_id;
    local.source_id = left_file.file_id;
    local.event_base = left_file.event_base;
}

void StartJoinPrefetch(RootJoinLocalState& local, const RootJoinGlobalState& global,
                       idx_t begin_task, idx_t end_task)
{
    if (!local.basket_prefetch || !local.basket_prefetch->Enabled())
    {
        return;
    }
    std::vector<RootPrefetchBasket> baskets;
    std::set<std::pair<TBranch*, uint32_t>> seen;
    for (idx_t index = begin_task; index < end_task; ++index)
    {
        const auto& task = global.tasks[index];
        const std::pair<const RootBasketTask*, TBranch*> sides[] = {
            {&task.left, local.left_reader.PhysicalBranch()},
            {&task.right, local.right_reader.PhysicalBranch()}
        };
        for (const auto& side : sides)
        {
            const auto& range = *side.first;
            auto* branch = side.second;
            if (!branch)
            {
                continue;
            }
            const auto* entries = branch->GetBasketEntry();
            const auto max_baskets = static_cast<uint64_t>(std::max(0, branch->GetMaxBaskets()));
            const auto basket_end = static_cast<uint64_t>(range.basket_id) + range.basket_count;
            if (basket_end > max_baskets)
            {
                throw IOException("ROOT structural join basket exceeds physical branch metadata");
            }
            for (uint64_t basket = range.basket_id; basket < basket_end; ++basket)
            {
                const auto id = static_cast<uint32_t>(basket);
                if (!seen.emplace(branch, id).second)
                {
                    continue;
                }
                const uint64_t begin = entries
                                           ? static_cast<uint64_t>(std::max<Long64_t>(0, entries[basket]))
                                           : range.entry_begin;
                const uint64_t end = entries && basket + 1 < max_baskets && entries[basket + 1] > entries[basket]
                                         ? static_cast<uint64_t>(entries[basket + 1]) : range.entry_end;
                baskets.push_back({branch, id, begin, end});
            }
        }
    }
    local.basket_prefetch->StartEntries(global.tasks[begin_task].begin, global.tasks[end_task - 1].end,
                                       std::move(baskets));
}

bool ClaimTask(const RootJoinBindData& bind, RootJoinGlobalState& global, RootJoinLocalState& local)
{
    const bool new_group = local.next_task_in_group >= local.task_group_end;
    idx_t index = 0;
    const auto* groups = global.task_groups.empty() ? nullptr : &global.task_groups[0];
    if (!ClaimRootFileTask(groups, global.task_groups.size(), global.next_group, local.next_task_in_group,
                           local.task_group_end, index, local.file_cache_bytes))
    {
        ResetFile(local);
        return false;
    }
    local.task = global.tasks[index];
    OpenTask(bind, global, local, local.task);
    if (new_group)
    {
        StartJoinPrefetch(local, global, index, local.task_group_end);
    }
    local.entry = local.task.begin;
    local.task_active = true;
    return true;
}

void ReadEntry(RootPathReader& reader, RootEntryReader& object_entry, uint64_t entry, RootJoinValues& result,
               RootNumericBuffer& page, std::vector<int32_t>& flat)
{
    result.values.clear();
    result.indices.clear();
    const auto started = reader.BeginNumericEntry(entry, &object_entry, static_cast<int64_t>(entry), page, flat);
    if (started.route == RootNumericEntryRoute::NONE)
    {
        return;
    }
    if (started.route == RootNumericEntryRoute::SERIALIZED_VALUES)
    {
        result.Append(page, flat, reader.IndexDepth());
        return;
    }
    while (reader.HasNumericPage())
    {
        const auto source = reader.ReadNumericPage(STANDARD_VECTOR_SIZE, page, flat);
        if (source == RootNumericPageSource::NONE)
        {
            break;
        }
        result.Append(page, flat, reader.IndexDepth());
    }
    reader.EndNumericPage();
}

int CompareKeys(const RootJoinValues& a, idx_t a_row, idx_t a_depth,
                const RootJoinValues& b, idx_t b_row, idx_t b_depth, idx_t common)
{
    for (idx_t i = 0; i < common; ++i)
    {
        const auto av = a.indices[a_row * a_depth + i];
        const auto bv = b.indices[b_row * b_depth + i];
        if (av != bv)
        {
            return av < bv ? -1 : 1;
        }
    }
    return 0;
}

void LoadEntry(const RootJoinBindData& bind, RootJoinGlobalState& global, RootJoinLocalState& local)
{
    if (local.entry > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ||
        local.entry > std::numeric_limits<uint64_t>::max() - local.event_base)
    {
        throw IOException("ROOT structural join entry or event identifier exceeds supported bounds");
    }
    if (local.basket_prefetch)
    {
        local.basket_prefetch->AdvanceEntry(local.entry);
    }
    RootEntryReader object_entry(local.object_reader);
    object_entry.Begin(local.entry);
    {
        RootAtomicTimingScope timing(global.reader_decode_timing, global.reader_timing_enabled);
        ReadEntry(local.left_reader, object_entry, local.entry, local.left_values, local.page, local.flat_indices);
        ReadEntry(local.right_reader, object_entry, local.entry, local.right_values, local.page, local.flat_indices);
    }
    RootAtomicTimingScope timing(global.reader_prepare_timing, global.reader_timing_enabled);
    const auto depth = Side(bind, false).index_names.size();
    local.right_order.resize(local.right_values.values.size());
    std::iota(local.right_order.begin(), local.right_order.end(), idx_t(0));
    std::sort(local.right_order.begin(), local.right_order.end(), [&](idx_t a, idx_t b)
    {
        const auto comparison = CompareKeys(local.right_values, a, depth, local.right_values, b, depth, bind.key_depth);
        return comparison < 0 || (comparison == 0 && a < b);
    });
    if (const auto debug_event = RootDiagnosticEventFk();
        debug_event && *debug_event >= local.event_base &&
        *debug_event - local.event_base == local.entry)
    {
        const auto left_depth = Side(bind, true).index_names.size();
        const auto left_parent = left_depth && !local.left_values.indices.empty() ? local.left_values.indices[0] : -1;
        const auto right_parent = depth && !local.right_values.indices.empty() ? local.right_values.indices[0] : -1;
        std::fprintf(stderr, "[ROOT4DUCKDB][JOIN_DEBUG] tid=%llu stage=structural_entry event_fk=%llu "
                     "left_path=%s right_path=%s entry=%llu left_values=%zu right_values=%zu "
                     "right_indexed_rows=%zu first_left_parent=%d first_right_parent=%d\n",
                     static_cast<unsigned long long>(RootDiagnosticTid()),
                     static_cast<unsigned long long>(*debug_event),
                     Side(bind, true).logical_path.c_str(), Side(bind, false).logical_path.c_str(),
                     static_cast<unsigned long long>(local.entry), local.left_values.values.size(),
                     local.right_values.values.size(), local.right_order.size(), left_parent, right_parent);
    }
    local.left_cursor = 0;
    local.match_cursor = 0;
    local.match_end = 0;
}

bool NextPair(ClientContext& context, const RootJoinBindData& bind, RootJoinGlobalState& global,
              RootJoinLocalState& local)
{
    for (;;)
    {
        if (local.match_cursor < local.match_end)
        {
            return true;
        }
        const auto left_depth = Side(bind, true).index_names.size();
        const auto right_depth = Side(bind, false).index_names.size();
        while (local.left_cursor < local.left_values.values.size())
        {
            const auto row = local.left_cursor++;
            const auto begin = std::lower_bound(local.right_order.begin(), local.right_order.end(), row,
                [&](idx_t right, idx_t left)
                {
                    return CompareKeys(local.right_values, right, right_depth, local.left_values, left, left_depth,
                                       bind.key_depth) < 0;
                });
            const auto end = std::upper_bound(begin, local.right_order.end(), row,
                [&](idx_t left, idx_t right)
                {
                    return CompareKeys(local.left_values, left, left_depth, local.right_values, right, right_depth,
                                       bind.key_depth) < 0;
                });
            if (begin != end)
            {
                local.matched_left = row;
                local.match_cursor = static_cast<idx_t>(begin - local.right_order.begin());
                local.match_end = static_cast<idx_t>(end - local.right_order.begin());
                return true;
            }
        }
        if (!local.task_active || local.entry >= local.task.end)
        {
            local.task_active = false;
            if (!ClaimTask(bind, global, local))
            {
                return false;
            }
        }
        if ((local.entry & 1023U) == 0 || local.entry == local.task.begin)
        {
            context.InterruptCheck();
        }
        LoadEntry(bind, global, local);
        ++local.entry;
    }
}

void WriteColumn(const RootJoinColumn& column, const DatasetBindData& bind, const RootJoinLocalState& local,
                 idx_t source_row, Vector& output, idx_t output_row)
{
    const auto& values = column.left ? local.left_values : local.right_values;
    const auto depth = bind.index_names.size();
    if (column.column == 0)
    {
        output.SetValue(output_row, Value::UBIGINT(local.event_base + local.entry - 1));
    }
    else if (static_cast<idx_t>(column.column) <= depth)
    {
        output.SetValue(output_row, Value::INTEGER(values.indices[source_row * depth + column.column - 1]));
    }
    else if (column.column == bind.value_column)
    {
        if (!WriteNumericValue(output, output_row, values.values[source_row]))
        {
            throw IOException("ROOT structural join encountered a nonnumeric indexed value type");
        }
    }
    else if (column.column == bind.source_id_column)
    {
        output.SetValue(output_row, Value(local.source_id));
    }
    else if (column.column == bind.entry_id_column)
    {
        output.SetValue(output_row, Value::UBIGINT(local.entry - 1));
    }
    else
    {
        throw InternalException("Invalid ROOT structural join result column");
    }
}

} // namespace

} // namespace duckdb::rootlake
