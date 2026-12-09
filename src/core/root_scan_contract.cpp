#include "root4duckdb/core/root_scan_contract.hpp"

namespace duckdb::rootlake
{

void ConfigureRootRelationScan(TableFunction& function)
{
    function.filter_pushdown = true;
    function.filter_prune = true;
    function.projection_pushdown = true;
    function.order_preservation_type = OrderPreservationType::NO_ORDER;
}

} // namespace duckdb::rootlake
