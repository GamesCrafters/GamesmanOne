# Self-tests for the shared mock games in tests/common/games.
#
# The gamesman_mock_games label selects these tests: `ctest -L
# gamesman_mock_games`, or `@cmake-tools.CTest:gamesman_mock_games` in the
# filter of the VS Code Testing view. LABELS replaces the default labels, so the
# defaults, unit and gamesman_core, are listed too.
add_library_test(mock_game_test gamesman_core
    SOURCES
    mock_game_api_test.cpp
    mock_game_graph_test.cpp
    mock_game_graphs_test.cpp
    mock_game_test.cpp
    EXTRA_LIBS
    gamesman_mock_games
    LABELS
    unit
    gamesman_core
    gamesman_mock_games
)
