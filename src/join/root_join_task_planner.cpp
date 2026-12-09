#include "root4duckdb/dataset/root_file_task_scheduler.hpp"
#include "root4duckdb/join/root_join_task_planner.hpp"

#include "root4duckdb/core/root_runtime_settings.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "duckdb/common/exception.hpp"
#include "root4duckdb/dataset/root_dataset_task_planner.hpp"
#include "duckdb/storage/buffer_manager.hpp"

#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>

namespace duckdb::rootlake::join_planning
{

void PlanTasks(ClientContext& context, const RootJoinBindData& bind, RootJoinGlobalState& state)
{
    auto& allocator = BufferManager::GetBufferManager(context).GetBufferAllocator();
    DatasetGlobalState left(allocator);
    DatasetGlobalState right(allocator);
    const auto& left_bind = bind.left->Cast<DatasetBindData>();
    const auto& right_bind = bind.right->Cast<DatasetBindData>();
    DatasetTaskPlanner planner;
    planner.Plan(context, left_bind, left, nullptr);
    planner.Plan(context, right_bind, right, nullptr);
    const auto task_less = [](const DatasetGlobalState& plan, const RootBasketTask& a, const RootBasketTask& b)
    {
        const auto& af = plan.file_plans[a.file_plan_idx];
        const auto& bf = plan.file_plans[b.file_plan_idx];
        return std::tie(af.file_id, a.entry_begin, a.entry_end) <
               std::tie(bf.file_id, b.entry_begin, b.entry_end);
    };
    std::sort(left.tasks.begin(), left.tasks.end(),
              [&](const RootBasketTask& a, const RootBasketTask& b) { return task_less(left, a, b); });
    std::sort(right.tasks.begin(), right.tasks.end(),
              [&](const RootBasketTask& a, const RootBasketTask& b) { return task_less(right, a, b); });
    idx_t l = 0;
    idx_t r = 0;
    while (l < left.tasks.size() && r < right.tasks.size())
    {
        const auto& a = left.tasks[l];
        const auto& b = right.tasks[r];
        const auto& af = left.file_plans[a.file_plan_idx];
        const auto& bf = right.file_plans[b.file_plan_idx];
        if (af.file_id < bf.file_id)
        {
            ++l;
            continue;
        }
        if (af.file_id > bf.file_id)
        {
            ++r;
            continue;
        }
        if (af.root_uri != bf.root_uri || af.tree_name != bf.tree_name || af.event_base != bf.event_base)
        {
            throw IOException("ROOT structural join source identity differs between indexed paths");
        }
        const auto begin = std::max(a.entry_begin, b.entry_begin);
        const auto end = std::min(a.entry_end, b.entry_end);
        if (begin < end)
        {
            state.tasks.push_back({a, b, begin, end});
        }
        if (a.entry_end <= b.entry_end)
        {
            ++l;
        }
        if (b.entry_end <= a.entry_end)
        {
            ++r;
        }
    }
    if (left.scheduled_read_bytes > std::numeric_limits<uint64_t>::max() - right.scheduled_read_bytes)
    {
        throw IOException("ROOT join indexed byte total exceeds UINT64");
    }
    state.indexed_bytes = left.scheduled_read_bytes + right.scheduled_read_bytes;
    state.left_file_plans = std::move(left.file_plans);
    state.right_file_plans = std::move(right.file_plans);
    for (idx_t begin = 0; begin < state.tasks.size();)
    {
        const auto end = RootFileTaskGroupEnd(begin, state.tasks.size(), [&](idx_t index)
        {
            const auto& task = state.tasks[index];
            const auto& first = state.tasks[begin];
            return task.left.file_plan_idx == first.left.file_plan_idx &&
                   task.right.file_plan_idx == first.right.file_plan_idx;
        });
        state.task_groups.push_back({begin, end,
            std::max(left_bind.root_access.tree_cache_bytes, right_bind.root_access.tree_cache_bytes)});
        begin = end;
    }
    const auto runtime = RootRuntimeSettings::From(context);
    const auto min_cap = [](idx_t a, idx_t b) { return a == 0 ? b : b == 0 ? a : std::min(a, b); };
    if (left_bind.estimated_reader_bytes > std::numeric_limits<uint64_t>::max() - right_bind.estimated_reader_bytes)
    {
        throw InvalidInputException("ROOT structural join reader memory estimate overflows");
    }
    state.worker_limit = runtime.ResolveWorkers("structural_join", state.task_groups.size(), 0,
        min_cap(left_bind.max_open_files, right_bind.max_open_files),
        min_cap(left_bind.memory_budget_bytes, right_bind.memory_budget_bytes),
        left_bind.estimated_reader_bytes + right_bind.estimated_reader_bytes);
}

} // namespace duckdb::rootlake::join_planning
