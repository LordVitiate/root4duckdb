#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_COMPACTION_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_COMPACTION_HPP

#include "duckdb/common/common.hpp"

#include <functional>
#include <string>

namespace duckdb
{
class DatabaseInstance;

namespace rootlake
{

void CompactRootIndexParquet(DatabaseInstance& database, const std::string& staging_root, bool compact_passthrough,
                             const std::function<void(idx_t, idx_t)>& progress);

} // namespace rootlake
} // namespace duckdb

#endif
