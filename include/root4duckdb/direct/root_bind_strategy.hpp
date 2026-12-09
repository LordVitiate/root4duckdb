#ifndef ROOT4DUCKDB_DIRECT_ROOT_BIND_STRATEGY_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_BIND_STRATEGY_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"

#include <string>
#include <vector>

namespace duckdb::rootlake::direct
{

class RootFileInspectContext;
class RootScanSchemaBuilder;

class IRootBindStrategy
{
  public:
    virtual ~IRootBindStrategy() noexcept = default;
    virtual bool TryBind(RootFileInspectContext& context, RootScanBindData& bind_data,
                         RootScanSchemaBuilder& schema_builder, std::vector<std::string>& return_names,
                         std::vector<LogicalType>& return_types) const = 0;
};

} // namespace duckdb::rootlake::direct

#endif
