# Tests for core/concurrency.h
add_executable(gamesman_concurrency_test concurrency_test.cpp)
target_link_libraries(gamesman_concurrency_test PRIVATE
    common_flags
    GTest::gtest_main
)
if(OpenMP_FOUND)
    target_link_libraries(gamesman_concurrency_test PRIVATE
        OpenMP::OpenMP_CXX
    )
endif()
include(GoogleTest)
gtest_add_tests(
    TARGET gamesman_concurrency_test
    EXTRA_ARGS --gtest_catch_exceptions=0
    TEST_LIST discovered_tests
)

# Every test in this executable uses GM_NUM_CPUS threads, so each one reserves
# that many cores. This keeps `ctest -j` from oversubscribing the machine
# without listing tests by name.
set_tests_properties(${discovered_tests}
    PROPERTIES
    LABELS "concurrency;gamesman_concurrency"
    PROCESSORS ${GamesmanOne_NUM_CPUS}
)
