list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_join_optimizer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_join_bind_data.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_join_global_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_join_values.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_join_local_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_join_task_planner.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_join_execute.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
