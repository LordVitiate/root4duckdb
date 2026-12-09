#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_BINDER_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_BINDER_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"

namespace duckdb::rootlake::direct
{

class RootScanBinder final
{
  public:
    unique_ptr<FunctionData> Bind(ClientContext& context, TableFunctionBindInput& input,
                                  vector<LogicalType>& return_types, vector<string>& return_names) const;

  private:
    void ConfigureOptions(RootScanBindData& bind_data, ClientContext& context, TableFunctionBindInput& input) const;
    bool LoadRequestedDictionary(ClientContext& context, TableFunctionBindInput& input) const;
};

} // namespace duckdb::rootlake::direct

#endif
