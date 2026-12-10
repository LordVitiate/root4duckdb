# DuckDB may already restrict C API exports to the entrypoint.
get_target_property(_root4duckdb_bootstrap_link_options ${LOADABLE_EXTENSION_NAME} LINK_OPTIONS)
set(_root4duckdb_duckdb_export_option
    "LINKER:--version-script=${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}_loadable_exports.map")
target_link_options(${LOADABLE_EXTENSION_NAME} PRIVATE "LINKER:-z,noexecstack")
if(NOT _root4duckdb_duckdb_export_option IN_LIST _root4duckdb_bootstrap_link_options)
    set(ROOT4DUCKDB_BOOTSTRAP_VERSION_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/../src/core/root_bootstrap.map")
    set_property(TARGET ${LOADABLE_EXTENSION_NAME} APPEND PROPERTY LINK_DEPENDS
        "${ROOT4DUCKDB_BOOTSTRAP_VERSION_SCRIPT}")
    target_link_options(${LOADABLE_EXTENSION_NAME} PRIVATE
        "LINKER:--version-script=${ROOT4DUCKDB_BOOTSTRAP_VERSION_SCRIPT}")
endif()
