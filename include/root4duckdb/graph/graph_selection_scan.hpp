#ifndef ROOT4DUCKDB_GRAPH_GRAPH_SELECTION_SCAN_HPP
#define ROOT4DUCKDB_GRAPH_GRAPH_SELECTION_SCAN_HPP

#include "root4duckdb/graph/graph_selection_key.hpp"
#include "duckdb/execution/operator/scan/physical_table_scan.hpp"

namespace duckdb::rootlake::graph
{
class GraphKeyCollector;

class GraphSelectionScan final : public PhysicalTableScan
{
  public:
    GraphSelectionScan(PhysicalPlan& plan, PhysicalTableScan& scan, GraphKeyCollector& collector,
                       vector<GraphSelectionKey> keys);
    void BuildPipelines(Pipeline& current, MetaPipeline& meta_pipeline) override;
    InsertionOrderPreservingMap<string> ParamsToString() const override;

  private:
    static unique_ptr<GlobalTableFunctionState> InitGlobal(ClientContext& context, TableFunctionInitInput& input);
    static unique_ptr<LocalTableFunctionState> InitLocal(ExecutionContext& context, TableFunctionInitInput& input,
                                                          GlobalTableFunctionState* global);
    GraphKeyCollector& collector;
    vector<GraphSelectionKey> keys;
    table_function_init_global_t original_global;
    table_function_init_local_t original_local;
};
}

#endif
