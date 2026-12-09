#ifndef ROOT4DUCKDB_DIRECT_ROOT_PHYSICAL_BIND_STRATEGY_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_PHYSICAL_BIND_STRATEGY_HPP

#include "root4duckdb/direct/root_bind_strategy.hpp"

class TTree;

namespace duckdb::rootlake::direct
{

class RootPhysicalBindStrategy final : public IRootBindStrategy
{
  public:
    bool TryBind(RootFileInspectContext& context, RootScanBindData& bind_data, RootScanSchemaBuilder& schema_builder,
                 std::vector<std::string>& return_names, std::vector<LogicalType>& return_types) const override;

  private:
    std::vector<RootPrimitiveBranch> CollectPrimitiveBranches(TTree& tree) const;
};

} // namespace duckdb::rootlake::direct

#endif
