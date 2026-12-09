#include "root4duckdb/core/root_debug.hpp"
#include "root4duckdb/core/root_debug_lifetime_sentinel.hpp"

namespace duckdb
{

RootDebugLifetimeSentinel::~RootDebugLifetimeSentinel()
{
    RootDebug("LIFETIME.MEMBERS_DESTROYED", label);
}

} // namespace duckdb
