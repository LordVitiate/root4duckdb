#ifndef ROOT4DUCKDB_DIRECT_ROOT_HISTOGRAM_BIND_STRATEGY_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_HISTOGRAM_BIND_STRATEGY_HPP

#include "root4duckdb/direct/root_bind_strategy.hpp"

namespace duckdb::rootlake::direct
{

class RootHistogramBindStrategy final : public IRootBindStrategy
{
  public:
    bool TryBind(RootFileInspectContext& context, RootScanBindData& bind_data, RootScanSchemaBuilder& schema_builder,
                 std::vector<std::string>& return_names, std::vector<LogicalType>& return_types) const override;
};

} // namespace duckdb::rootlake::direct

#endif
