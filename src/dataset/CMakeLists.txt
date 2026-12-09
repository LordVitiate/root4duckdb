list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_catalog.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_path_predicates.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_predicates.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_filters.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_entry_selection.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_global_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_local_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_bind_data.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_task_planner.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_file_task_scheduler.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_scan_binder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_scan_state_factory.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_access_plan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_file.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_scan_executor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_execution.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_materialization.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_selection.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_structural_filter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_structural_lineage.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_scan_explain.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
