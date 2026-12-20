add_subdirectory(arraydb)

# database_*_test.cpp share one fixture and are split only so they compile in
# parallel. database_test.cpp instantiates the tests from all of them.
add_library_test(db_test gamesman_core
    SOURCES
    database_test.cpp
    database_storage_test.cpp
    database_segmentation_test.cpp
    database_component_test.cpp
    database_persistence_test.cpp
    db_manager_test.cpp
)
