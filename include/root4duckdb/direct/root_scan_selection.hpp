#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_SELECTION_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_SELECTION_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_scan_local_state.hpp"

namespace duckdb
{
class ClientContext;

namespace rootlake::direct::execution
{

CacheResult ReadAndCacheSelectedEntry(ClientContext& context, const RootScanBindData& bind_data,
                                      RootScanGlobalState& gstate, RootScanLocalState& lstate);

} // namespace rootlake::direct::execution
} // namespace duckdb

#endif
