# Mock game graph viewer. See README.md.
#
# This is a project of its own, so that it can be built without gamesman_core
# and does not affect the main build.
cmake_minimum_required(VERSION 3.25)

project(MockGraphViewer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

cmake_path(SET GAMESMAN_ROOT NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../..")

# Turns graphs into web pages. Targets that link this library provide the
# functions declared in mock_game_graph.h.
add_library(gamesman_mock_graph_viewer STATIC
    mock_graph_html.cpp
    mock_graph_solver.cpp
)
target_include_directories(gamesman_mock_graph_viewer PUBLIC
    ${GAMESMAN_ROOT}/src
    ${GAMESMAN_ROOT}/tests
)
target_compile_definitions(gamesman_mock_graph_viewer PRIVATE
    MOCK_GRAPH_VIEWER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/viewer"
)

add_executable(mock_graph_viewer
    demo_graphs.cpp
    main.cpp
    ${GAMESMAN_ROOT}/tests/common/games/mock_game_graph.cpp
    ${GAMESMAN_ROOT}/tests/common/games/mock_game_graphs.cpp
)
target_link_libraries(mock_graph_viewer PRIVATE gamesman_mock_graph_viewer)

foreach(target gamesman_mock_graph_viewer mock_graph_viewer)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
endforeach()
