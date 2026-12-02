# Concurrency tests for the database module and the Array Database. The code
# under test is part of gamesman_core, which is linked the same way as in
# the unit tests. The tests create at most 4 threads each.
add_concurrency_test(db_concurrency_test gamesman_core
    SOURCES
    database_test.cpp
    arraydb/atomic_record_test.cpp
    arraydb/atomic_record_array_test.cpp
    PROCESSORS
    4
)
