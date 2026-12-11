add_subdirectory(data_structures)
add_subdirectory(db)

# Tests for the header-only core/concurrency.h. There is no library target to
# test, so common_flags stands in for it. Without OpenMP its concurrent types
# are not atomic, so the tests need OpenMP. They also need OpenMP to report all
# cores, because UniqueThreadIdsInParallelRegion sizes its team from
# omp_get_max_threads().
add_concurrency_test(gamesman_concurrency_test common_flags
    REQUIRES_OPENMP
    SOURCES
    concurrency_test.cpp
    OMP_NUM_THREADS
    ${GamesmanOne_NUM_CPUS}
)
