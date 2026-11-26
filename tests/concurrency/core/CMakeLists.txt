# Tests for the header-only core/concurrency.h. There is no library target to
# test, so common_flags stands in for it.
add_concurrency_test(gamesman_concurrency_test common_flags
    SOURCES
    concurrency_test.cpp
)
