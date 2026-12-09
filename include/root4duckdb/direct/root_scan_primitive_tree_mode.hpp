#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_PRIMITIVE_TREE_MODE_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_PRIMITIVE_TREE_MODE_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_scan_local_state.hpp"
#include "duckdb/common/types/data_chunk.hpp"

namespace duckdb
{
class ClientContext;

namespace rootlake::direct::execution
{

bool PassesPrimitiveTreeFilters(ClientContext& context, const RootScanBindData& bind_data,
                                const RootScanGlobalState& gstate, RootScanLocalState& lstate, uint64_t entry);
void ProcessPrimitiveTree(ClientContext& context, const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                          RootScanLocalState& lstate, DataChunk& output);

} // namespace rootlake::direct::execution
} // namespace duckdb

#endif
