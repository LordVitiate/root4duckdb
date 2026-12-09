#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_STATE_FACTORY_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_STATE_FACTORY_HPP

#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake::direct
{

class RootScanStateFactory final
{
  public:
    unique_ptr<GlobalTableFunctionState> CreateGlobal(ClientContext& context, TableFunctionInitInput& input) const;
    unique_ptr<LocalTableFunctionState> CreateLocal(TableFunctionInitInput& input,
                                                    GlobalTableFunctionState* global_state_p) const;
};

} // namespace duckdb::rootlake::direct

#endif
