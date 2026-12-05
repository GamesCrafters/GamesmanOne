# Self-tests for the shared mock games in tests/common/games.
add_library_test(mock_game_test gamesman_core
    SOURCES
    mock_game_api_test.cpp
    mock_game_graph_test.cpp
    mock_game_graphs_test.cpp
    mock_game_test.cpp
    EXTRA_LIBS
    gamesman_mock_games
)
