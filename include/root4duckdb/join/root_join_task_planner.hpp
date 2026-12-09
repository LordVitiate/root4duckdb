#ifndef ROOT4DUCKDB_JOIN_ROOT_JOIN_TASK_PLANNER_HPP
#define ROOT4DUCKDB_JOIN_ROOT_JOIN_TASK_PLANNER_HPP

#include "root4duckdb/join/root_join_bind_data.hpp"
#include "root4duckdb/join/root_join_global_state.hpp"

namespace duckdb::rootlake::join_planning
{

void PlanTasks(ClientContext& context, const RootJoinBindData& bind, RootJoinGlobalState& state);

} // namespace duckdb::rootlake::join_planning

#endif
