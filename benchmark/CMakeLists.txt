if(ROOT4DUCKDB_BUILD_BENCHMARKS)
    find_package(benchmark CONFIG REQUIRED)
    find_package(ZLIB REQUIRED)

    add_executable(root_microbench
        selection_span_set_bench.cpp
        root_block_decoder_bench.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/serialized/root_selection_span_set.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/reader/root_block_decoder.cpp
    )
    target_compile_features(root_microbench PRIVATE cxx_std_17)
    target_include_directories(root_microbench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
    target_link_libraries(root_microbench PRIVATE benchmark::benchmark_main ZLIB::ZLIB ${CMAKE_DL_LIBS})
    set_target_properties(root_microbench PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extension/root")
    add_custom_target(root_microbench_smoke_check
        COMMAND $<TARGET_FILE:root_microbench>
                --benchmark_filter=SpanSelection/238907/96
                --benchmark_min_time=0.001
                --benchmark_repetitions=1
        DEPENDS root_microbench
        USES_TERMINAL
    )

    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "root_reader_benchmark currently requires Linux loadable-extension support")
    endif()
    add_executable(root_reader_benchmark root_reader_bench.cpp reader_benchmark.cpp)
    target_compile_features(root_reader_benchmark PRIVATE cxx_std_17)
    target_include_directories(root_reader_benchmark PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(root_reader_benchmark PRIVATE
        "$<$<COMPILE_LANG_AND_ID:CXX,GNU,Clang>:-Wall;-Wextra;-Wpedantic;-Wshadow;-Wconversion;-Wsign-conversion>"
    )
    target_link_libraries(root_reader_benchmark PRIVATE benchmark::benchmark duckdb_loadable_extensions core_functions_extension duckdb_static)
    add_dependencies(root_reader_benchmark ${LOADABLE_EXTENSION_NAME})
    set_target_properties(root_reader_benchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extension/root")
endif()

if(ROOT4DUCKDB_BUILD_BENCHMARK_FIXTURES)
    execute_process(COMMAND "${ROOT_CONFIG_EXECUTABLE}" --cflags
                    OUTPUT_VARIABLE _root4duckdb_fixture_cflags OUTPUT_STRIP_TRAILING_WHITESPACE)
    set(_root4duckdb_fixture_standard 17)
    if(_root4duckdb_fixture_cflags MATCHES "-std=c\\+\\+([0-9]+)")
        set(_root4duckdb_fixture_standard "${CMAKE_MATCH_1}")
    endif()

    get_filename_component(_root4duckdb_root_bindir "${ROOT_CONFIG_EXECUTABLE}" DIRECTORY)
    set(_root4duckdb_rootcling "${_root4duckdb_root_bindir}/rootcling")
    if(NOT EXISTS "${_root4duckdb_rootcling}")
        message(FATAL_ERROR "rootcling was not found next to root-config: ${_root4duckdb_rootcling}")
    endif()
    set(_root4duckdb_bench_dict "${CMAKE_CURRENT_BINARY_DIR}/BenchEventDict.cpp")
    add_custom_command(
        OUTPUT "${_root4duckdb_bench_dict}"
        COMMAND "${_root4duckdb_rootcling}" -f "${_root4duckdb_bench_dict}" -c
                "-I${CMAKE_CURRENT_SOURCE_DIR}"
                "${CMAKE_CURRENT_SOURCE_DIR}/BenchEvent.hpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/BenchEventLinkDef.h"
        DEPENDS BenchEvent.hpp BenchEventLinkDef.h
        VERBATIM
    )
    add_library(root_bench_fixture_types SHARED BenchEvent.cpp "${_root4duckdb_bench_dict}")
    target_include_directories(root_bench_fixture_types PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ROOT4DUCKDB_ROOT_INCDIR})
    target_link_libraries(root_bench_fixture_types PRIVATE ${ROOT4DUCKDB_ROOT_LINK_ITEMS})
    set_target_properties(root_bench_fixture_types PROPERTIES
        CXX_STANDARD "${_root4duckdb_fixture_standard}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extension/root"
    )
    add_custom_command(TARGET root_bench_fixture_types POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_BINARY_DIR}/BenchEventDict_rdict.pcm"
                "${CMAKE_BINARY_DIR}/extension/root/BenchEventDict_rdict.pcm"
        VERBATIM
    )

    add_executable(root_bench_fixture_generator generate_root_fixture.cpp)
    target_include_directories(root_bench_fixture_generator PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ROOT4DUCKDB_ROOT_INCDIR})
    target_link_libraries(root_bench_fixture_generator PRIVATE root_bench_fixture_types ${ROOT4DUCKDB_ROOT_LINK_ITEMS} EG)
    set_target_properties(root_bench_fixture_generator PROPERTIES
        CXX_STANDARD "${_root4duckdb_fixture_standard}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extension/root"
        BUILD_RPATH "$ORIGIN"
    )

    add_executable(root_bench_compass_object_generator generate_compass_object_fixture.cpp)
    target_include_directories(root_bench_compass_object_generator PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ROOT4DUCKDB_ROOT_INCDIR})
    target_link_libraries(root_bench_compass_object_generator PRIVATE root_bench_fixture_types ${ROOT4DUCKDB_ROOT_LINK_ITEMS})
    set_target_properties(root_bench_compass_object_generator PROPERTIES
        CXX_STANDARD "${_root4duckdb_fixture_standard}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extension/root"
        BUILD_RPATH "$ORIGIN"
    )

    add_custom_target(root_bench_fixture_generator_help_check
        COMMAND $<TARGET_FILE:root_bench_fixture_generator> --help
        DEPENDS root_bench_fixture_generator
        USES_TERMINAL
    )
    add_custom_target(root_bench_fixture_generator_compass_split_check
        COMMAND ${CMAKE_COMMAND}
                -DGENERATOR=$<TARGET_FILE:root_bench_fixture_generator>
                -DOUT=${CMAKE_CURRENT_BINARY_DIR}/fixture-smoke
                -P ${CMAKE_CURRENT_SOURCE_DIR}/test_fixture_generator.cmake
        DEPENDS root_bench_fixture_generator
        USES_TERMINAL
    )
    add_custom_target(root_bench_compass_object_generator_help_check
        COMMAND $<TARGET_FILE:root_bench_compass_object_generator> --help
        DEPENDS root_bench_compass_object_generator
        USES_TERMINAL
    )

    if(ROOT4DUCKDB_BUILD_BENCHMARKS)
        add_dependencies(root_reader_benchmark root_bench_fixture_types root_bench_fixture_generator
                         root_bench_compass_object_generator)
        add_custom_target(root_reader_benchmark_smoke_check
            COMMAND ${CMAKE_COMMAND}
                    -DGENERATOR=$<TARGET_FILE:root_bench_fixture_generator>
                    -DOBJECT_GENERATOR=$<TARGET_FILE:root_bench_compass_object_generator>
                    -DBENCHMARK=$<TARGET_FILE:root_reader_benchmark>
                    -DEXTENSION=$<TARGET_FILE:${LOADABLE_EXTENSION_NAME}>
                    -DDICTIONARY=$<TARGET_FILE:root_bench_fixture_types>
                    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/reader-benchmark-smoke
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/test_reader_benchmark.cmake
            DEPENDS root_reader_benchmark root_bench_fixture_generator root_bench_compass_object_generator
            USES_TERMINAL
        )
        add_custom_target(root_reader_benchmark_no_autoinstall_check
            COMMAND ${CMAKE_COMMAND} -E env HOME=/proc/root4duckdb-benchmark-nohome
                    ${CMAKE_COMMAND}
                    -DGENERATOR=$<TARGET_FILE:root_bench_fixture_generator>
                    -DBENCHMARK=$<TARGET_FILE:root_reader_benchmark>
                    -DEXTENSION=$<TARGET_FILE:${LOADABLE_EXTENSION_NAME}>
                    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/reader-benchmark-no-autoinstall
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/test_no_autoinstall.cmake
            DEPENDS root_reader_benchmark root_bench_fixture_generator
            USES_TERMINAL
        )
        add_custom_target(root_benchmark_checks
            DEPENDS root_microbench_smoke_check
                    root_bench_fixture_generator_compass_split_check
                    root_reader_benchmark_smoke_check
                    root_reader_benchmark_no_autoinstall_check
        )
    endif()

    unset(_root4duckdb_fixture_cflags)
    unset(_root4duckdb_fixture_standard)
    unset(_root4duckdb_root_bindir)
    unset(_root4duckdb_rootcling)
    unset(_root4duckdb_bench_dict)
endif()
