list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_aggregate_optimizer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_metadata_count_optimizer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_metadata_count_logical.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_metadata_count_operator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_aggregate_logical.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_aggregate_operator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_aggregate_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_aggregate_keys.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_aggregate_buffer.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
