#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_CURSOR_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_CURSOR_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_scan_local_state.hpp"

namespace duckdb::rootlake::direct::execution
{

bool ReadCursorPage(const RootScanBindData& bind_data, RootScanGlobalState& gstate, RootScanLocalState& lstate);
void EndEntryCursors(RootScanLocalState& lstate);

} // namespace duckdb::rootlake::direct::execution

#endif
