list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_debug.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_debug_operation_scope.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_debug_lifetime_sentinel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_diagnostics.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_io_diagnostic.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_diagnostic_scope.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_atomic_timing_scope.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dictionary.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_missing_dictionary_scope.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_file_open_result.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_file_opener.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_file_unavailable_exception.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_file_metadata.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_entry_intervals.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_input_resolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_lake_common.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_scan_contract.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_text.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_runtime_settings.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
