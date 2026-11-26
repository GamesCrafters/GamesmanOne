# Concurrency tests: tests that create threads on purpose (OpenMP parallel
# regions, std::thread, ...). They live in their own executables, separate from
# unit tests, so unit-test settings such as OMP_NUM_THREADS=1 never apply to
# them. Every test here is labeled "concurrency"; run them with
# `ctest -L concurrency`. See docs/unit_testing_conventions.md, Section 7.

# ==============================================================================
# add_concurrency_test
#
# Generates a GoogleTest executable of concurrency tests for an internal
# library, links required dependencies (including GoogleTest and OpenMP), and
# registers the discovered tests with CTest. Mirrors add_library_test in
# tests/unit/CMakeLists.txt.
#
# Does nothing when OpenMP is not found: without OpenMP, the concurrent types in
# core/concurrency.h are plain (non-atomic) types, so there is nothing
# thread-safe to test.
#
# Usage:
#   add_concurrency_test(<target_name> <library_to_test>
#                        SOURCES <source1> [<source2> ...]
#                        [EXTRA_LIBS <lib1> ...]
#                        [COMPILE_DEFINITIONS <def1> ...]
#                        [EXTRA_ARGS <arg1> ...]
#                        [LABELS <label1> ...]
#                        [PROCESSORS <count>]
#                        [TIMEOUT <seconds>])
#
# Positional Arguments:
#   <target_name>       - The name of the CMake executable target to create.
#   <library_to_test>   - The name of the internal library target being tested.
#                         This is automatically linked to the test executable.
#                         For header-only code, pass common_flags.
#
# Keyword Arguments:
#   SOURCES             - (Required) A list of C++ source files containing the
#                         tests.
#   EXTRA_LIBS          - (Optional) Additional dependencies to link against the
#                         test executable.
#   COMPILE_DEFINITIONS - (Optional) A list of preprocessor definitions to apply
#                         privately to the generated test executable.
#   EXTRA_ARGS          - (Optional) Extra command-line arguments passed to the
#                         test executable for every test.
#   LABELS              - (Optional) CTest labels added to every discovered
#                         test. The "concurrency" label is always applied. If
#                         omitted, the name of <library_to_test> is added.
#   PROCESSORS          - (Optional) Number of cores each test reserves, so
#                         `ctest -j` does not oversubscribe the machine. Must
#                         match the number of threads each test creates. If
#                         omitted, defaults to GamesmanOne_NUM_CPUS.
#   TIMEOUT             - (Optional) A timeout value in seconds applied to the
#                         tests. If omitted, defaults to 60.
# ==============================================================================
function(add_concurrency_test target_name library_to_test)
    set(options "")
    set(oneValueArgs PROCESSORS TIMEOUT)
    set(multiValueArgs SOURCES EXTRA_LIBS COMPILE_DEFINITIONS EXTRA_ARGS LABELS)
    cmake_parse_arguments(ARG "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "add_concurrency_test requires at least one file in SOURCES")
    endif()

    if(NOT OpenMP_FOUND)
        message(STATUS "Skipping concurrency test ${target_name}: OpenMP not found.")
        return()
    endif()

    add_executable(${target_name} ${ARG_SOURCES})

    # Delete previous profile data if line coverage is enabled
    if(TARGET coverage-delete)
        add_dependencies(${target_name} coverage-delete)
    endif()

    if(ARG_COMPILE_DEFINITIONS)
        target_compile_definitions(${target_name} PRIVATE ${ARG_COMPILE_DEFINITIONS})
    endif()

    target_link_libraries(${target_name}
        PRIVATE
        common_flags
        ${library_to_test}
        GTest::gtest_main
        GTest::gmock
        OpenMP::OpenMP_CXX
        ${ARG_EXTRA_LIBS}
    )

    # Build the CTest properties list. Every test reserves the same number of
    # cores, so properties apply to all discovered tests and no test needs to be
    # listed by name.
    set(TEST_PROPERTIES LABELS "concurrency")
    if(ARG_LABELS)
        foreach(label IN LISTS ARG_LABELS)
            list(APPEND TEST_PROPERTIES LABELS "${label}")
        endforeach()
    else()
        list(APPEND TEST_PROPERTIES LABELS "${library_to_test}")
    endif()

    if(ARG_PROCESSORS)
        list(APPEND TEST_PROPERTIES PROCESSORS ${ARG_PROCESSORS})
    else()
        list(APPEND TEST_PROPERTIES PROCESSORS ${GamesmanOne_NUM_CPUS})
    endif()

    if(ARG_TIMEOUT)
        list(APPEND TEST_PROPERTIES TIMEOUT ${ARG_TIMEOUT})
    else()
        list(APPEND TEST_PROPERTIES TIMEOUT 60) # 60 seconds
    endif()

    include(GoogleTest)
    gtest_discover_tests(${target_name}
        EXTRA_ARGS ${ARG_EXTRA_ARGS}
        PROPERTIES ${TEST_PROPERTIES}
    )
endfunction()

add_subdirectory(core)
