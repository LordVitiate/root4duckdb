if(NOT DEFINED GENERATOR OR NOT DEFINED OBJECT_GENERATOR OR NOT DEFINED BENCHMARK OR
   NOT DEFINED EXTENSION OR NOT DEFINED DICTIONARY OR NOT DEFINED OUT)
    message(FATAL_ERROR "GENERATOR, OBJECT_GENERATOR, BENCHMARK, EXTENSION, DICTIONARY and OUT are required")
endif()

get_filename_component(dictionary_dir "${DICTIONARY}" DIRECTORY)
if(NOT EXISTS "${dictionary_dir}/BenchEventDict_rdict.pcm")
    message(FATAL_ERROR "benchmark ROOT dictionary PCM is missing beside the fixture library")
endif()

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/compass_many_files" "${OUT}/compass_object_split99")

execute_process(
    COMMAND "${GENERATOR}" --profile compass --events 8 --files 2 --tracks 4 --out "${OUT}/compass_many_files"
    RESULT_VARIABLE physical_status OUTPUT_QUIET ERROR_VARIABLE physical_error
)
if(NOT physical_status EQUAL 0)
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "physical fixture generation failed: ${physical_error}")
endif()

execute_process(
    COMMAND "${OBJECT_GENERATOR}" --events 8 --files 2 --tracks-min 4 --tracks-max 6 --tpars 2
            --split-level 99 --payload-values 16 --switch-entry 100 --flush-entries 100
            --out "${OUT}/compass_object_split99"
    RESULT_VARIABLE object_status OUTPUT_QUIET ERROR_VARIABLE object_error
)
if(NOT object_status EQUAL 0)
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "object fixture generation failed: ${object_error}")
endif()

execute_process(
    COMMAND "${BENCHMARK}"
            "--root4duckdb-data=${OUT}"
            "--root4duckdb-extension=${EXTENSION}"
            "--root4duckdb-dictionary=${DICTIONARY}"
            "--root4duckdb-threads=1"
            "--root4duckdb-validate-only"
    RESULT_VARIABLE validation_status OUTPUT_VARIABLE validation_output ERROR_VARIABLE validation_error
)
if(NOT validation_status EQUAL 0)
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "reader benchmark validation failed: ${validation_error}\n${validation_output}")
endif()
if(NOT validation_output MATCHES "\\[OK\\] validated")
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "reader benchmark validation did not report success")
endif()

file(GLOB object_files "${OUT}/compass_object_split99/*.root")
list(SORT object_files)
string(JOIN "\n" object_file_list ${object_files})
file(WRITE "${OUT}/real-files.txt" "${object_file_list}\n")

execute_process(
    COMMAND "${BENCHMARK}"
            "--root4duckdb-files=${OUT}/real-files.txt"
            "--root4duckdb-extension=${EXTENSION}"
            "--root4duckdb-dictionary=${DICTIONARY}"
            "--root4duckdb-path=/R4DCompassWideEvent/vecTrack"
            "--root4duckdb-column=chi2tot"
            "--root4duckdb-label=External_Smoke"
            "--root4duckdb-threads=1"
            "--root4duckdb-validate-only"
    RESULT_VARIABLE external_status OUTPUT_VARIABLE external_output ERROR_VARIABLE external_error
)
if(NOT external_status EQUAL 0)
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "external-list benchmark validation failed: ${external_error}\n${external_output}")
endif()
if(NOT external_output MATCHES "\\[OK\\] validated 3 benchmark variants")
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "external-list benchmark did not validate auto/serialized/object")
endif()

file(GLOB physical_files "${OUT}/compass_many_files/*.root")
list(SORT physical_files)
string(JOIN "\n" physical_file_list ${physical_files})
file(WRITE "${OUT}/physical-files.txt" "${physical_file_list}\n")

execute_process(
    COMMAND "${BENCHMARK}"
            "--root4duckdb-files=${OUT}/physical-files.txt"
            "--root4duckdb-extension=${EXTENSION}"
            "--root4duckdb-dictionary=${DICTIONARY}"
            "--root4duckdb-suite=compass-depth"
            "--root4duckdb-label=COMPASS_Depth_Smoke"
            "--root4duckdb-threads=1"
            "--benchmark_filter=ROOTReader/COMPASS_Depth_Smoke/L1_TrackScalar_chi2tot/auto/T1$"
            "--benchmark_min_time=0.01"
            "--benchmark_repetitions=1"
    RESULT_VARIABLE suite_status OUTPUT_VARIABLE suite_output ERROR_VARIABLE suite_error
)
if(NOT suite_status EQUAL 0)
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "COMPASS depth suite smoke failed: ${suite_error}\n${suite_output}")
endif()
set(suite_log "${suite_output}\n${suite_error}")
if(NOT suite_log MATCHES "COMPASS_Depth_Smoke/L1_TrackScalar_chi2tot/auto/T1")
    file(REMOVE_RECURSE "${OUT}")
    message(FATAL_ERROR "COMPASS depth suite did not execute the filtered scalar workload")
endif()

execute_process(
    COMMAND "${BENCHMARK}"
            "--root4duckdb-data=${OUT}"
            "--root4duckdb-extension=${EXTENSION}"
            "--root4duckdb-dictionary=${DICTIONARY}"
            "--root4duckdb-threads=1"
            "--benchmark_filter=ROOTReader/COMPASS_Wide_Split99/Full/(serialized|object)/T1$"
            "--benchmark_min_time=0.01"
            "--benchmark_repetitions=1"
    RESULT_VARIABLE benchmark_status OUTPUT_VARIABLE benchmark_output ERROR_VARIABLE benchmark_error
)
file(REMOVE_RECURSE "${OUT}")
if(NOT benchmark_status EQUAL 0)
    message(FATAL_ERROR "reader benchmark failed: ${benchmark_error}\n${benchmark_output}")
endif()
if(NOT benchmark_output MATCHES "COMPASS_Wide_Split99/Full/serialized/T1" OR
   NOT benchmark_output MATCHES "COMPASS_Wide_Split99/Full/object/T1")
    message(FATAL_ERROR "reader benchmark did not execute both forced reader routes")
endif()
