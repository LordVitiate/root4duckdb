#include "root4duckdb/direct/root_scan_pruning.hpp"
#include "root4duckdb/direct/root_scan_bind_data.hpp"

namespace duckdb::rootlake::direct
{

void RootScanCollectPruningHints(ClientContext&, LogicalGet& get, FunctionData* bind_data,
                                 vector<unique_ptr<Expression>>& filters)
{
    if (!bind_data)
    {
        return;
    }
    auto& bind = bind_data->Cast<RootScanBindData>();
    if (bind.IsSemanticMode() || bind.IsPrimitiveTreeMode())
    {
        bind.entry_pruning = IntersectRootUnsignedRanges(bind.entry_pruning, CollectRootUnsignedRange(get, 0, filters));
    }
}

} // namespace duckdb::rootlake::direct
