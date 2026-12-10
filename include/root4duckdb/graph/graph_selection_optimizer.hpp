#ifndef ROOT4DUCKDB_GRAPH_GRAPH_SELECTION_OPTIMIZER_HPP
#define ROOT4DUCKDB_GRAPH_GRAPH_SELECTION_OPTIMIZER_HPP

namespace duckdb
{
class ExtensionLoader;
namespace rootlake::graph
{
void RegisterGraphSelectionOptimizer(ExtensionLoader& loader);
}
}

#endif
