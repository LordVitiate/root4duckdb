list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_bloom_codec.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_bloom_builder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_bloom_filter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_filter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_basket_accumulator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_path_plan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_builder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_file_index_metadata.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_metadata.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_schema.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_compaction.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_pipeline_utils.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_publisher.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_bind_data.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_binder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_global_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_build_lock.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_staging.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_coordinator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_result_writer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_recovery.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_index_reconciliation.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
