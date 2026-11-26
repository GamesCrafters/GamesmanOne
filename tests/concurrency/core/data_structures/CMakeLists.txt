# The tests create at most 10 threads each. TIMEOUT matches the unit tests in
# tests/unit/core/data_structures/.
add_concurrency_test(data_structures_concurrency_test data_structures
    SOURCES
    concurrent_bitset_test.cpp
    EXTRA_LIBS
    gamesman_memory
    PROCESSORS
    10
    TIMEOUT
    10
)
