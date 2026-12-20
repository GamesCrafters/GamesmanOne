add_subdirectory(game)
add_subdirectory(uwapi)

add_library_test(types_test gamesman_core
    SOURCES
    move_array_test.cpp
    position_array_test.cpp
    position_hash_set_test.cpp
    position_static_hash_set_test.cpp
    simd_test.cpp
    tier_array_test.cpp
    tier_hash_map_test.cpp
    tier_hash_set_test.cpp
    tier_position_array_test.cpp
    tier_position_hash_set_test.cpp
    tier_position_static_hash_set_test.cpp
    tier_queue_test.cpp
    tier_stack_test.cpp
    tier_to_ptr_chained_hash_map_test.cpp
)
