add_subdirectory(data_structures)
add_subdirectory(db)
add_subdirectory(hash)
add_subdirectory(headless)
add_subdirectory(solvers)
add_subdirectory(types)

add_library_test(gamesman_memory_test gamesman_memory
    SOURCES
    gamesman_memory_test.cpp
    EXTRA_LIBS
    $<$<BOOL:${OpenMP_FOUND}>:OpenMP::OpenMP_CXX>
)

add_library_test(misc_test misc
    SOURCES
    misc_test.cpp
)

# Single-threaded tests for the header-only concurrency.h. There is no library
# target to test, so common_flags stands in for it. OpenMP is linked so that
# _OPENMP is defined and the OpenMP code paths are compiled. Tests that create
# threads live in tests/concurrency/core/.
add_library_test(concurrency_test common_flags
    SOURCES
    concurrency_test.cpp
    EXTRA_LIBS
    $<$<BOOL:${OpenMP_FOUND}>:OpenMP::OpenMP_CXX>
)

add_library_test(game_manager_test gamesman_core
    SOURCES
    game_manager_test.cpp
    EXTRA_LIBS
    gamesman_mock_games
)

add_library_test(gamesman_headless_test gamesman_core
    SOURCES
    gamesman_headless_test.cpp
    EXTRA_LIBS
    gamesman_mock_games
    json-c
)
