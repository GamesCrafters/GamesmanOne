"""GamesmanOne E2E Game Implementation Tests
Runs "gamesman test" on every game and variant in GAME_TESTS_PRESUBMIT, with
the fixed seed GAME_TEST_SEED. The test subcommand checks a game's own
implementation, such as hashing, move generation and tiers. A non-zero exit
code means it found a problem.

The output of "gamesman test" is shown only for variants that fail. Pass -s to
see it live.

Usage in root project directory:
    # Test every game
    GAMESMAN_PRESET=<cmake_preset> pytest tests/e2e/test_game_impl.py -v

    # Test only some games
    GAMESMAN_PRESET=<cmake_preset> pytest tests/e2e/test_game_impl.py -v \\
        --games=breakthrough,mills
"""

import subprocess

import pytest

from games import GAME_TEST_SEED, GAME_TESTS_PRESUBMIT, expand_variants


@pytest.mark.parametrize("game,variant_id", expand_variants(GAME_TESTS_PRESUBMIT))
def test_game_implementation(
    game: str,
    variant_id: int,
    gamesman_config: tuple[str, dict[str, str]],
) -> None:
    """Runs the built-in test of one variant of one game."""
    bin_path, run_env = gamesman_config
    cmd = [bin_path, "test", game, str(variant_id), f"--seed={GAME_TEST_SEED}"]

    # The output is not captured here, so that pytest captures it and shows it
    # with the failure.
    result = subprocess.run(cmd, env=run_env, check=False)

    assert result.returncode == 0, (
        f"'{' '.join(cmd)}' exited with code {result.returncode}"
    )
