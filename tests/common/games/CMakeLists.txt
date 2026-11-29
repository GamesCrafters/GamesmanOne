# Mock games shared by unit tests. See mock_game.h.
#
# This library does not link gamesman_core: gamesman_core is an OBJECT library,
# and linking it here as well as in a test executable would add its objects
# twice. Test executables link gamesman_core themselves (add_library_test does
# this), which resolves the Game Manager and solver symbols used here.
add_library(gamesman_mock_games STATIC
    mock_game.cpp
    mock_game_api.cpp
    mock_game_graph.cpp
    mock_game_graphs.cpp
)
target_include_directories(gamesman_mock_games PUBLIC ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(gamesman_mock_games
    PRIVATE common_flags
    PUBLIC GTest::gtest
)
