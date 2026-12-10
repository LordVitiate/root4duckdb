# Registration entrypoints stay at the extension root.
set(ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_extension.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/read_root.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_build_index.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/read_root_dataset.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_dataset_stats.cpp
)

foreach(ROOT4DUCKDB_MODULE IN ITEMS core reader serialized direct index dataset join aggregate graph histogram iceberg)
    add_subdirectory(${ROOT4DUCKDB_MODULE})
endforeach()

set(EXTENSION_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
set(ROOT4DUCKDB_ICEBERG_SOURCES ${ROOT4DUCKDB_ICEBERG_SOURCES} PARENT_SCOPE)
