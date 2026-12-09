#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_ENTRY_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_ENTRY_HPP

#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_scan_local_state.hpp"

#include <cstdint>

namespace duckdb::rootlake::direct::execution
{

void FlushEntryProgress(RootScanGlobalState& global, RootScanLocalState& local);
void ReportEntryProgress(RootScanGlobalState& global);
bool ClaimEntryBatch(RootScanGlobalState& global, RootScanLocalState& local);
bool AdvanceSelectedEntry(RootScanGlobalState& global, RootScanLocalState& local);
int64_t CheckedRootEntryId(uint64_t entry);

} // namespace duckdb::rootlake::direct::execution

#endif
