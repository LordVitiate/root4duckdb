list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_histogram_types.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_histogram_binder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_histogram_schema.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_histogram_detail.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_histogram_materializer.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
