list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/graph_selection_optimizer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/graph_key_collector.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/graph_selection_scan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/graph_root_selection.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
