# Mock Graph Viewer

Draws any `MockGameGraph` (see [mock_game_graph.h](../../common/games/mock_game_graph.h))
as an interactive web page. The page is a single HTML file that works offline.
It has been tested in Chrome and in WebKit, the engine of Safari. Building the
viewer takes a C++17 compiler and CMake, and nothing else. It is not part of the
main build.

## Usage

```sh
# From the root directory of the project:
cmake -S tests/tools/mock_graph_viewer -B build/mock_graph_viewer
cmake --build build/mock_graph_viewer

# Writes build/TinyRegular.html and prints its path. Run without arguments for
# a list of all graphs.
build/mock_graph_viewer/mock_graph_viewer TinyRegular build/TinyRegular.html
open build/TinyRegular.html  # xdg-open on Linux
```

To view a new graph from `mock_game_graphs.h`, add it to `kGraphs` in
[main.cpp](main.cpp).

To view a graph that only exists inside a test, temporarily add
`add_subdirectory(tools/mock_graph_viewer)` to `tests/CMakeLists.txt`, add
`gamesman_mock_graph_viewer` in front of `gamesman_mock_games` in the list of
libraries of the test, and call `WriteMockGraphHtml` (see
[mock_graph_html.h](mock_graph_html.h)) from the test.

## Reading the Graph

| Look | Meaning |
|---|---|
| Green, red, yellow, blue | Win, lose, tie, and draw |
| Gray | Undecided: the value cannot be determined, see below |
| `Win 3`, or `W3` from further away | Value and remoteness. Draws have no remoteness |
| Number below the outcome | Position hash |
| Bold text and border | Primitive |
| Dashed border | Legal, but unreachable from the initial position |
| Dotted red border | Illegal position that a move leads to |
| `start` | Initial position |
| Stack with `×12` | Group of 12 positions with the same outcome, or range of outcomes |
| `+3` in a corner | 3 children are not shown |
| Dark arrow, light arrow | Best move, other move. The label is the move |

Values and remotenesses are computed by [mock_graph_solver.cpp](mock_graph_solver.cpp)
with the rules of the backward induction solver. Graphs do not have to pass
`Validate`. The problems it reports are listed next to the graph, and positions
whose value depends on them are undecided.

## Views

Large graphs are never drawn all at once, unless you ask for it.

- **Everything** shows all positions. This is the default for up to 120
  positions, and possible for up to 2,500. From far away, only colors, outcomes,
  and best moves are shown.
- **Focus** shows one position, its parents, and the next few moves. Positions
  that do not fit are grouped by outcome. This is the default for larger graphs.
- **Overview** shows one node per outcome, or one node per tier if that would be
  too many. Double-click a tier to see its outcomes.

| Input | Effect |
|---|---|
| Click | Show details and highlight moves, colored by their value |
| Double-click a position | Focus on it, or show all of its moves if it has a `+` |
| Double-click a group or tier | Open it |
| Drag, scroll | Pan, zoom |
| `F`, `+`, `-` | Fit to window, zoom in, zoom out |
| Arrow keys, `Enter`, `Esc` | Move the selection, double-click it, clear it |
| `/` | Search for positions |

The address of the page identifies the view, for example `#focus=2:15` for
position 15 of tier 2, so the back button and bookmarks work.

`DemoTiers`, `DemoBroken`, `DemoLarge` (1,892 positions), and `DemoHuge` (73,771
positions) are made-up graphs for trying out the viewer.

## Files

| File | Contents |
|---|---|
| `mock_graph_solver.*` | Solves a graph |
| `mock_graph_html.*` | Writes the page |
| `viewer/model.js` | Decides which parts of the graph to show |
| `viewer/layout.js` | Computes positions of nodes and routes of moves |
| `viewer/app.js`, `viewer/index.html`, `viewer/style.css` | User interface |
| `demo_graphs.*`, `main.cpp` | Demo graphs and command line interface |

The files in `viewer/` are read whenever a page is written, so changing them
does not require a rebuild.
