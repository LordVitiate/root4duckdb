#ifndef ROOT4DUCKDB_CORE_ROOT_DEBUG_LIFETIME_SENTINEL_HPP
#define ROOT4DUCKDB_CORE_ROOT_DEBUG_LIFETIME_SENTINEL_HPP

namespace duckdb
{

struct RootDebugLifetimeSentinel final
{
    const char* label = "unknown";
    ~RootDebugLifetimeSentinel();
};

} // namespace duckdb

#endif
