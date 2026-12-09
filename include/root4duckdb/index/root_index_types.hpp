#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_TYPES_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_TYPES_HPP

#include <cstdint>

namespace duckdb::rootlake
{

enum class IndexBuildPhase : uint8_t { PREPARING, INSPECTING, RESTORING, INDEXING, COMPACTING, PUBLISHING, COMPLETED };

} // namespace duckdb::rootlake

#endif
