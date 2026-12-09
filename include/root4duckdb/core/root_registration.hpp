#ifndef ROOT4DUCKDB_CORE_ROOT_REGISTRATION_HPP
#define ROOT4DUCKDB_CORE_ROOT_REGISTRATION_HPP

#include "duckdb/main/extension/extension_loader.hpp"

namespace duckdb
{

void RegisterReadRoot(ExtensionLoader& loader);

namespace rootlake
{

void RegisterRootBuildIndex(ExtensionLoader& loader);
void RegisterReadRootDataset(ExtensionLoader& loader);
void RegisterRootDatasetStats(ExtensionLoader& loader);

} // namespace rootlake
} // namespace duckdb

#endif
