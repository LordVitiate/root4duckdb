list(APPEND ROOT4DUCKDB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/root_selection_span_set.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_primitive_decoder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_codec_utils.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_codec.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_nested_codec.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_nested_fixed.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_branch_plan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_nested_plan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_plan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_plan_layout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_reader_mode.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_deep.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_basket_cache.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_basket_utils.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_reader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/root_serialized_leaf_reader.cpp
)
set(ROOT4DUCKDB_SOURCES ${ROOT4DUCKDB_SOURCES} PARENT_SCOPE)
