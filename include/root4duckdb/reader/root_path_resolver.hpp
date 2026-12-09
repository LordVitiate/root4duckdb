#ifndef ROOT4DUCKDB_READER_ROOT_PATH_RESOLVER_HPP
#define ROOT4DUCKDB_READER_ROOT_PATH_RESOLVER_HPP

#include "root4duckdb/reader/root_offset_types.hpp"

namespace duckdb::rootlake
{

/// Resolves a logical path through ROOT streamer metadata.
class PathResolver
{
  public:
    /// Resolves a path or throws on incompatible streamer metadata.
    static std::vector<PathLevel> Resolve(TClass* root_class, const std::vector<std::string>& fields);
    /// Resolves a path without crossing an exception boundary.
    static std::vector<PathLevel> TryResolve(TClass* root_class, const std::vector<std::string>& fields) noexcept;
};

} // namespace duckdb::rootlake

#endif
