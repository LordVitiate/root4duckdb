#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_direct_scheduler.hpp"

#include <algorithm>

namespace duckdb::rootlake::direct
{

RootScanGlobalState::RootScanGlobalState() = default;
RootScanGlobalState::~RootScanGlobalState() = default;

idx_t RootScanGlobalState::MaxThreads() const
{
    return force_single_thread ? 1 : std::max<idx_t>(1, worker_limit);
}

} // namespace duckdb::rootlake::direct
