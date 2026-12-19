# Code coverage support for the C++ library and Google Test suite.
#
# Configure with:
#   cmake -S . -B build-cov -DARENAEDM_ENABLE_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug
# Then:
#   cmake --build build-cov --target coverage
#
# The `coverage` target writes:
#   ${CMAKE_BINARY_DIR}/coverage/summary.txt
# and, when gcovr or lcov is available, an HTML report under coverage/.

function(arenaedm_enable_coverage target)
    if(NOT ARENAEDM_ENABLE_COVERAGE)
        return()
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "ARENAEDM_ENABLE_COVERAGE requires GCC or Clang")
    endif()
    target_compile_options(${target} PRIVATE --coverage -O0 -g)
    get_target_property(_type ${target} TYPE)
    if(_type STREQUAL "EXECUTABLE" OR _type STREQUAL "SHARED_LIBRARY" OR _type STREQUAL "MODULE_LIBRARY")
        target_link_options(${target} PRIVATE --coverage)
    else()
        target_link_libraries(${target} PUBLIC --coverage)
    endif()
endfunction()

function(arenaedm_add_coverage_target)
    if(NOT ARENAEDM_BUILD_TESTS)
        message(FATAL_ERROR "ARENAEDM_ENABLE_COVERAGE requires ARENAEDM_BUILD_TESTS=ON")
    endif()

    find_program(ARENAEDM_GCOV gcov)
    find_program(ARENAEDM_GCOVR gcovr)
    find_program(ARENAEDM_LCOV lcov)
    find_program(ARENAEDM_GENHTML genhtml)

    set(_coverage_dir "${CMAKE_BINARY_DIR}/coverage")
    set(_gcov_script "${CMAKE_BINARY_DIR}/coverage-gcov.cmake")
    file(WRITE "${_gcov_script}" "
set(coverage_dir \"${_coverage_dir}\")
file(MAKE_DIRECTORY \"\${coverage_dir}\")
file(GLOB_RECURSE gcda_files \"${CMAKE_BINARY_DIR}/*.gcda\")
if(NOT gcda_files)
    message(FATAL_ERROR \"No .gcda files found. Run the unit tests first.\")
endif()
set(report \"\${coverage_dir}/gcov.txt\")
file(WRITE \"\${report}\" \"\")
foreach(gcda \${gcda_files})
    get_filename_component(gcda_dir \"\${gcda}\" DIRECTORY)
    execute_process(
        COMMAND \"${ARENAEDM_GCOV}\" -pb \"\${gcda}\"
        WORKING_DIRECTORY \"\${gcda_dir}\"
        OUTPUT_VARIABLE gcov_out
        ERROR_VARIABLE gcov_err
    )
    file(APPEND \"\${report}\" \"\${gcov_out}\\n\")
endforeach()
file(WRITE \"\${coverage_dir}/summary.txt\"
     \"gcov output is in \${report}. Install gcovr for line-coverage percentages.\\n\")
")

    if(ARENAEDM_GCOVR)
        add_custom_target(coverage
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_coverage_dir}"
            COMMAND "${CMAKE_CTEST_COMMAND}" --output-on-failure
            COMMAND "${ARENAEDM_GCOVR}"
                    --root "${CMAKE_SOURCE_DIR}"
                    --object-directory "${CMAKE_BINARY_DIR}"
                    --exclude "${CMAKE_SOURCE_DIR}/tests/"
                    --exclude "${CMAKE_BINARY_DIR}/"
                    --print-summary
                    --txt "${_coverage_dir}/summary.txt"
                    --html-details "${_coverage_dir}/index.html"
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            COMMENT "Run Google Test suite and collect C++ coverage with gcovr"
            VERBATIM
        )
    elseif(ARENAEDM_LCOV AND ARENAEDM_GENHTML)
        add_custom_target(coverage
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_coverage_dir}"
            COMMAND "${CMAKE_CTEST_COMMAND}" --output-on-failure
            COMMAND "${ARENAEDM_LCOV}" --capture --directory "${CMAKE_BINARY_DIR}"
                    --output-file "${_coverage_dir}/coverage.info"
                    --rc lcov_branch_coverage=0
            COMMAND "${ARENAEDM_LCOV}" --remove "${_coverage_dir}/coverage.info"
                    "/usr/*" "*/tests/*" --output-file "${_coverage_dir}/coverage.info"
            COMMAND "${ARENAEDM_GENHTML}" "${_coverage_dir}/coverage.info"
                    --output-directory "${_coverage_dir}"
            COMMAND "${ARENAEDM_LCOV}" --summary "${_coverage_dir}/coverage.info"
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            COMMENT "Run Google Test suite and collect C++ coverage with lcov"
            VERBATIM
        )
    else()
        add_custom_target(coverage
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_coverage_dir}"
            COMMAND "${CMAKE_CTEST_COMMAND}" --output-on-failure
            COMMAND "${CMAKE_COMMAND}" -P "${_gcov_script}"
            COMMAND "${CMAKE_COMMAND}" -E echo
                    "Coverage counters written to ${_coverage_dir}/gcov.txt. Install gcovr for a line-coverage summary."
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            COMMENT "Run Google Test suite and collect C++ coverage with gcov"
            VERBATIM
        )
    endif()
    add_dependencies(coverage arenaedm-unittests)
endfunction()
