"""Central game definitions for all E2E tests.

Each entry names a game by its CLI internal name and lists the IDs of the
variants to test. These are the identifiers used by the gamesman binary.

NOTE: .github/workflows/presubmit.yml reads HEADLESS_GAMES and
GAME_TESTS_PRESUBMIT from this file by running it as a script (see the end of
the file), so they need no copy there. .github/workflows/postsubmit.yml still
keeps its own copy of the entries GAME_TESTS_POSTSUBMIT adds.
"""

from collections.abc import Iterable

# ---------------------------------------------------------------------------
# CLI internal game names — single source of truth for all test lists
# ---------------------------------------------------------------------------


class Game:
    BREAKTHROUGH = "breakthrough"
    DSHOGI = "dshogi"
    FSVP = "fsvp"
    GATES = "gates"
    GOBBLETG = "gobbletg"
    MALLQUEENSCHESS = "mallqueenschess"
    MILLS = "mills"
    MKAOOA = "mkaooa"
    MTTT = "mttt"
    MTTTIER = "mtttier"
    NEUTRON = "neutron"
    QUIXO = "quixo"
    TEEKO = "teeko"
    WINKERS = "winkers"


# Number of Breakthrough boards: the length of kBoards in
# src/games/breakthrough/breakthrough.c. Update it when appending a board.
BREAKTHROUGH_NUM_VARIANTS = 54


# ---------------------------------------------------------------------------
# Variant lists
#
# Each list below has one entry per game: (game_cli_name, variant_ids), or in
# the headless lists (game_cli_name, variant_ids, has_autogui), where
# has_autogui applies to all of the game's variants. variant_ids is a list, a
# range, or a list with ranges unpacked into it:
#   [18, 90]                    variants 18 and 90
#   range(15)                   variants 0 to 14
#   [0, *range(3, 9), 12, 13]   variants 0, 3 to 8, 12 and 13
# expand_variants() turns a list into one tuple per variant.
# ---------------------------------------------------------------------------

GameVariants = tuple[str, Iterable[int]]
HeadlessGameVariants = tuple[str, Iterable[int], bool]


def expand_variants(entries: list[tuple]) -> list[tuple]:
    """Returns one tuple per variant listed.

    Each entry (game_cli_name, variant_ids, *rest) becomes
    (game_cli_name, variant_id, *rest) for each variant_id in variant_ids.
    """
    return [
        (game, variant_id, *rest)
        for game, variant_ids, *rest in entries
        for variant_id in variant_ids
    ]


# ---------------------------------------------------------------------------
# Headless (automated) tests — small games that can be solved in CI
# ---------------------------------------------------------------------------
HEADLESS_GAMES: list[HeadlessGameVariants] = [
    (Game.FSVP, [10], False),  # Regular
    (Game.MTTT, [0], False),  # Regular
    (Game.MKAOOA, [0], True),  # Regular
    (Game.MILLS, [72], True),  # Tier
    (Game.MTTTIER, [0], True),  # Tier
    (Game.QUIXO, [1, 2], True),  # Tier
]

# ---------------------------------------------------------------------------
# Headless manual tests — large pre-solved games (require local database)
# ---------------------------------------------------------------------------
HEADLESS_MANUAL_GAMES: list[HeadlessGameVariants] = [
    (Game.DSHOGI, [0], True),  # Regular
    (Game.GATES, [0], False),  # Tier
    (Game.GOBBLETG, [0], True),  # Tier
    (Game.MILLS, [0, 72, 144, 234, 236, 312, 314, 318, 320, 396, 450], True),  # Tier
    (Game.NEUTRON, [0], True),  # Regular
    (Game.QUIXO, [0], True),  # Tier
    (Game.TEEKO, [0, 1], True),  # Regular
    (Game.WINKERS, [0], True),  # Tier
]

# ---------------------------------------------------------------------------
# Game implementation tests
#
# Each variant runs: gamesman test <game> <variant_id> --seed=<GAME_TEST_SEED>
# A non-zero exit code means the test failed. test_game_impl.py runs
# GAME_TESTS_PRESUBMIT.
# ---------------------------------------------------------------------------

# Fixed seed for all game implementation tests
GAME_TEST_SEED = 42

# Presubmit (fast variants, run on every PR)
GAME_TESTS_PRESUBMIT: list[GameVariants] = [
    (Game.BREAKTHROUGH, range(BREAKTHROUGH_NUM_VARIANTS)),  # All boards
    (Game.DSHOGI, [0]),
    (Game.FSVP, range(15)),  # Sizes 4 to 12, 20, 50, 60, 70, 80 and 90
    (Game.GOBBLETG, [0]),
    (Game.MILLS, [18, 90]),
    (Game.MKAOOA, [0]),
    (Game.MTTT, [0]),
    (Game.MTTTIER, [0]),
    (Game.QUIXO, [1, 2]),
    (Game.TEEKO, [0, 1]),
    (Game.WINKERS, [0]),
]

# Postsubmit (complete list: all presubmit variants plus slower ones)
# NOTE: The CI matrix in postsubmit.yml lists only the *additional* entries
#       below (not the presubmit ones, which already ran on the same push).
#       Keep in sync with the e2e-game-test matrix in
#       .github/workflows/postsubmit.yml
GAME_TESTS_POSTSUBMIT: list[GameVariants] = [
    *GAME_TESTS_PRESUBMIT,
    (Game.GATES, [0]),
    (Game.MALLQUEENSCHESS, [0]),
    (Game.MILLS, [162, 216, 234, 235, 236, 238, 240, 246, 306, 378, 450, 522]),
    (Game.NEUTRON, [0]),
    (Game.QUIXO, [0]),
]

# ---------------------------------------------------------------------------
# Interactive tests
# ---------------------------------------------------------------------------

# Ordered list matching the interactive menu (sorted by formal name).
# Used to compute menu selection indices.
GAMES: list[str] = [
    Game.MALLQUEENSCHESS,
    Game.BREAKTHROUGH,
    Game.DSHOGI,
    Game.FSVP,
    Game.GATES,
    Game.GOBBLETG,
    Game.MKAOOA,
    Game.MILLS,
    Game.NEUTRON,
    Game.QUIXO,
    Game.TEEKO,
    Game.MTTTIER,
    Game.MTTT,
    Game.WINKERS,
]

# Interactive test matrix: (game_name, game_options)
INTERACTIVE_GAMES: list[tuple[str, list[int]]] = [
    (Game.MALLQUEENSCHESS, []),
    (Game.DSHOGI, []),
    (Game.FSVP, [0]),
    (Game.FSVP, [6]),
    (Game.GATES, []),
    (Game.GOBBLETG, []),
    (Game.MKAOOA, []),
    (Game.MILLS, [0, 1, 0, 0, 0]),
    (Game.MILLS, [1, 1, 0, 0, 0]),
    (Game.MILLS, [2, 1, 0, 0, 0]),
    (Game.MILLS, [3, 1, 0, 0, 0]),
    (Game.MILLS, [4, 1, 0, 0, 0]),
    (Game.MILLS, [5, 1, 0, 0, 0]),
    (Game.MILLS, [6, 1, 0, 0, 0]),
    (Game.MILLS, [7, 1, 0, 0, 0]),
    (Game.MILLS, [3, 0, 0, 0, 0]),
    (Game.MILLS, [3, 1, 1, 0, 0]),
    (Game.MILLS, [3, 1, 2, 0, 0]),
    (Game.MILLS, [3, 1, 0, 1, 0]),
    (Game.MILLS, [3, 1, 0, 2, 0]),
    (Game.MILLS, [3, 1, 0, 0, 1]),
    (Game.NEUTRON, []),
    (Game.QUIXO, [0]),
    (Game.QUIXO, [1]),
    (Game.QUIXO, [2]),
    (Game.TEEKO, []),
    (Game.MTTTIER, []),
    (Game.MTTT, []),
    (Game.WINKERS, []),
]


if __name__ == "__main__":
    # Prints the games in the list named by the argument, sorted and
    # comma-separated. For example, "python3 tests/e2e/games.py HEADLESS_GAMES"
    # prints "fsvp,mills,mkaooa,mttt,mtttier,quixo". presubmit.yml uses it to
    # decide which games to test.
    import sys

    print(",".join(sorted({entry[0] for entry in globals()[sys.argv[1]]})))
