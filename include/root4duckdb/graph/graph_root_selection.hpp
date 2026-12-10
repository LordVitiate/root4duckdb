#ifndef ROOT4DUCKDB_GRAPH_GRAPH_ROOT_SELECTION_HPP
#define ROOT4DUCKDB_GRAPH_GRAPH_ROOT_SELECTION_HPP

#include "root4duckdb/graph/graph_selection_key.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb::rootlake::graph
{
bool SupportsRootSelection(const FunctionData& bind);
unique_ptr<FunctionData> RootEntrySelection(const FunctionData& bind, const vector<GraphSelectionKey>& keys,
                                            const GraphKeyRows& rows);
}

#endif
