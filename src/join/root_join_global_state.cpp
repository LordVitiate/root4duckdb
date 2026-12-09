#include "root4duckdb/join/root_join_global_state.hpp"

namespace duckdb::rootlake
{

idx_t RootJoinGlobalState::MaxThreads() const
{
    return worker_limit;
}

} // namespace duckdb::rootlake
