#ifndef ROOT4DUCKDB_AGGREGATE_ROOT_METADATA_COUNT_OPTIMIZER_HPP
#define ROOT4DUCKDB_AGGREGATE_ROOT_METADATA_COUNT_OPTIMIZER_HPP

namespace duckdb
{
class ExtensionLoader;
namespace rootlake
{
void RegisterRootMetadataCountOptimizer(ExtensionLoader& loader);
}
}

#endif
