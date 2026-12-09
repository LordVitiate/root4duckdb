if(NOT DEFINED GENERATOR OR NOT DEFINED BENCHMARK OR NOT DEFINED EXTENSION OR NOT DEFINED OUT)
    message(FATAL_ERROR "GENERATOR, BENCHMARK, EXTENSION and OUT are required")
endif()

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/compass_many_files")

execute_process(
    COMMAND "${GENERATOR}" --profile compass --events 8 --files 2 --tracks 4 --out "${OUT}/compass_many_files"
    RESULT_VARIABLE generation_status OUTPUT_QUIET ERROR_VARIABLE generation_error
)
if(NOT generation_status EQUAL 0)
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "physical fixture generation failed: ${generation_error}")
endif()

execute_process(
    COMMAND "${BENCHMARK}"
            "--root4duckdb-data=${OUT}"
            "--root4duckdb-extension=${EXTENSION}"
            "--root4duckdb-threads=1"
            "--benchmark_filter=ROOTReader/COMPASS_Physical_ManyFiles/Full/auto/T1$"
            "--benchmark_min_time=0.01"
            "--benchmark_repetitions=1"
    RESULT_VARIABLE benchmark_status OUTPUT_VARIABLE benchmark_output ERROR_VARIABLE benchmark_error
)
file(REMOVE_RECURSE "${OUT}")
if(NOT benchmark_status EQUAL 0)
    message(FATAL_ERROR "no-autoinstall benchmark failed: ${benchmark_error}\n${benchmark_output}")
endif()
set(benchmark_log "${benchmark_output}\n${benchmark_error}")
if(NOT benchmark_log MATCHES "COMPASS_Physical_ManyFiles/Full/auto/T1")
    message(FATAL_ERROR "no-autoinstall benchmark did not execute the expected case:\n${benchmark_log}")
endif()
