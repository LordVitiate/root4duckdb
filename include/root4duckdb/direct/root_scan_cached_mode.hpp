#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_CACHED_MODE_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_CACHED_MODE_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_scan_local_state.hpp"
#include "root4duckdb/reader/root_scalar_actual.hpp"
#include "duckdb/common/types/data_chunk.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace duckdb
{
class ClientContext;

namespace rootlake::direct::execution
{

void BindCachedIndexSources(const RootScanBindData& bind_data, const RootScanGlobalState& gstate,
                            RootScanLocalState& lstate);
std::optional<int32_t> ResolveCachedIndexValue(const RootScanBindData& bind_data, const RootScanLocalState& lstate,
                                               idx_t col_idx, size_t elem_idx);
rootlake::RootScalarActual CachedScalar(const RootScanBindData& bind_data, const RootScanLocalState& lstate,
                                        idx_t col_idx, uint64_t entry, size_t elem_idx);
bool PassesCachedFilters(ClientContext& context, const RootScanBindData& bind_data, const RootScanGlobalState& gstate,
                         RootScanLocalState& lstate, uint64_t entry, size_t elem_idx, bool entry_only);
void ProcessCachedEntry(ClientContext& context, const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                        RootScanLocalState& lstate, DataChunk& output, idx_t& out_count);

} // namespace rootlake::direct::execution
} // namespace duckdb

#endif
