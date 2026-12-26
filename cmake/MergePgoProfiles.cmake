# Cross-platform helper invoked by the `pgo-merge` custom target.
# Supports LLVM (llvm-profdata) and MSVC (pgomgr).

if(PGO_TOOL_KIND STREQUAL "LLVM")
    file(GLOB _raw_files "${PGO_DIR}/*.profraw")
    if(NOT _raw_files)
        message(FATAL_ERROR "No .profraw files found in '${PGO_DIR}'. Run the instrumented binary first to collect profile data.")
    endif()
    list(LENGTH _raw_files _raw_count)
    message(STATUS "Merging ${_raw_count} LLVM raw profile(s) into '${OUTPUT}'")
    execute_process(
        COMMAND "${PGO_TOOL}" merge "-output=${OUTPUT}" ${_raw_files}
        RESULT_VARIABLE _merge_res
    )
    if(NOT _merge_res EQUAL 0)
        message(FATAL_ERROR "llvm-profdata merge failed with exit code ${_merge_res}")
    endif()
elseif(PGO_TOOL_KIND STREQUAL "MSVC")
    file(GLOB _pgc_files "${PGO_DIR}/*.pgc")
    if(RUNTIME_DIR)
        file(GLOB _runtime_pgc_files "${RUNTIME_DIR}/*.pgc")
        list(APPEND _pgc_files ${_runtime_pgc_files})
        list(REMOVE_DUPLICATES _pgc_files)
    endif()
    if(NOT _pgc_files)
        message(FATAL_ERROR "No .pgc files found in '${PGO_DIR}' or '${RUNTIME_DIR}'. Run the instrumented binary first to collect profile data.")
    endif()
    list(LENGTH _pgc_files _pgc_count)
    message(STATUS "Merging ${_pgc_count} MSVC .pgc profile(s) into '${OUTPUT}'")
    execute_process(
        COMMAND "${PGO_TOOL}" /merge ${_pgc_files} "${OUTPUT}"
        RESULT_VARIABLE _merge_res
    )
    if(NOT _merge_res EQUAL 0)
        message(FATAL_ERROR "pgomgr /merge failed with exit code ${_merge_res}")
    endif()
else()
    message(FATAL_ERROR "Unknown PGO_TOOL_KIND='${PGO_TOOL_KIND}'")
endif()
