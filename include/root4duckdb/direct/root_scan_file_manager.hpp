#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_FILE_MANAGER_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_FILE_MANAGER_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"
#include "root4duckdb/direct/root_scan_global_state.hpp"
#include "root4duckdb/direct/root_scan_local_state.hpp"

namespace duckdb::rootlake::direct
{

/// Opens, reuses, and closes one ROOT input per local state.
class RootScanFileManager final
{
  public:
    void Open(const RootScanBindData& bind_data, RootScanGlobalState& gstate, RootScanLocalState& target,
              const std::string& file_path, bool synchronize_open) const;
    void Reset(RootScanGlobalState& gstate, RootScanLocalState& local_state, bool completed) const;
    bool EnsureReady(const RootScanBindData& bind_data, RootScanGlobalState& gstate,
                     RootScanLocalState& local_state) const;
};

} // namespace duckdb::rootlake::direct

#endif
