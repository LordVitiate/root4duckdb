#include "root4duckdb/dataset/root_dataset_task_planner.hpp"
#include <unistd.h>
#include "root4duckdb/dataset/root_dataset_scan_state_factory.hpp"
#include "root4duckdb/dataset/root_dataset_bind_data.hpp"
#include "root4duckdb/dataset/root_dataset_global_state.hpp"
#include "root4duckdb/dataset/root_dataset_local_state.hpp"
#include "root4duckdb/core/root_runtime_settings.hpp"
#include "duckdb/storage/buffer_manager.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <system_error>
#include <utility>

namespace duckdb::rootlake
{

unique_ptr<NodeStatistics> DatasetScanStateFactory::Cardinality(const FunctionData* bind_data) const
{
    if (!bind_data)
    {
        return nullptr;
    }
    const auto& bind = bind_data->Cast<DatasetBindData>();
    return make_uniq<NodeStatistics>(bind.estimated_cardinality, bind.estimated_cardinality);
}

unique_ptr<GlobalTableFunctionState> DatasetScanStateFactory::CreateGlobal(ClientContext& context,
                                                                           TableFunctionInitInput& input) const
{
    auto& bind = input.bind_data->Cast<DatasetBindData>();
    auto global = make_uniq<DatasetGlobalState>(BufferManager::GetBufferManager(context).GetBufferAllocator());
    global->scan_column_ids = input.column_ids;
    if (input.projection_ids.empty())
    {
        global->output_column_ids = input.column_ids;
    }
    else
    {
        global->output_column_ids.reserve(input.projection_ids.size());
        for (const auto projection_id : input.projection_ids)
        {
            if (projection_id >= input.column_ids.size())
            {
                throw InternalException("Invalid ROOT table-function projection id");
            }
            global->output_column_ids.push_back(input.column_ids[projection_id]);
        }
    }
    global->row_limit = bind.row_limit;
    if (const auto* mode = std::getenv("ROOT4DUCKDB_SCAN_PROGRESS"))
    {
        global->report_scan_progress = std::strcmp(mode, "log") == 0 || std::strcmp(mode, "1") == 0 ||
                                       std::strcmp(mode, "bar") == 0;
        global->log_scan_progress = global->report_scan_progress &&
                                    (std::strcmp(mode, "log") == 0 || !isatty(STDERR_FILENO));
        if (global->report_scan_progress)
        {
            global->progress_path = bind.logical_path;
        }
    }
    // Synthetic projections need only metadata; public columns require ROOT reads.
    const auto public_column_count = static_cast<column_t>(bind.entry_id_column + 1);
    const bool no_materialized_projection =
        global->output_column_ids.empty() ||
        std::none_of(global->output_column_ids.begin(), global->output_column_ids.end(),
                     [public_column_count](column_t column)
                     {
                         return column < public_column_count;
                     });
    const bool has_materialized_filters =
        input.filters && (input.filters->HasFilters() || input.filters->HasMultiColumnFilters());
    global->metadata_count_only = !has_materialized_filters && bind.path_predicates.empty() &&
                                  bind.structural_filters.empty() &&
                                  !bind.entry_selection_active && !bind.entry_pruning.known &&
                                  !bind.event_pruning.known &&
                                  no_materialized_projection;
    if (global->metadata_count_only)
    {
        DatasetTaskPlanner().PlanMetadataCount(context, bind, *global);
    }
    else
    {
        DatasetTaskPlanner().Plan(context, bind, *global, input.filters);
    }
    if (!global->metadata_count_only)
    {
        const auto runtime = RootRuntimeSettings::From(context);
        global->worker_limit = runtime.ResolveWorkers("dataset", global->task_groups.size(), 0,
                                                       bind.max_open_files, bind.memory_budget_bytes,
                                                       bind.estimated_reader_bytes);
    }
    global->progress_started = std::chrono::steady_clock::now();
    return global;
}

unique_ptr<LocalTableFunctionState> DatasetScanStateFactory::CreateLocal() const
{
    auto local = make_uniq<DatasetLocalState>();
    return local;
}

} // namespace duckdb::rootlake
