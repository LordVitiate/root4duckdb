#ifndef ROOT4DUCKDB_GRAPH_GRAPH_KEY_COLLECTOR_HPP
#define ROOT4DUCKDB_GRAPH_GRAPH_KEY_COLLECTOR_HPP

#include "root4duckdb/graph/graph_selection_key.hpp"
#include "duckdb/execution/physical_operator.hpp"

namespace duckdb::rootlake::graph
{
class GraphKeyCollector final : public PhysicalOperator
{
  public:
    GraphKeyCollector(PhysicalPlan& plan, PhysicalOperator& child, vector<GraphSelectionKey> keys);
    string GetName() const override;
    bool ParallelOperator() const override;
    bool RequiresOperatorFinalize() const override;
    unique_ptr<GlobalOperatorState> GetGlobalOperatorState(ClientContext&) const override;
    OperatorResultType Execute(ExecutionContext&, DataChunk& input, DataChunk& output,
                               GlobalOperatorState& state, OperatorState&) const override;
    OperatorFinalResultType OperatorFinalize(Pipeline&, Event&, ClientContext&,
                                               OperatorFinalizeInput& input) const override;
    bool ReadKeys(GraphKeyRows& rows, bool& budget_exceeded);

  private:
    vector<GraphSelectionKey> keys;
};
}

#endif
