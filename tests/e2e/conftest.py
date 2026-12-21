"""Shared fixtures for E2E tests."""

import os
import pytest


def pytest_addoption(parser: pytest.Parser) -> None:
    parser.addoption(
        "--games",
        default="",
        help="Comma-separated CLI game names, such as 'mills,quixo'. Runs only "
        "the game/variant tests of these games. Default: all games.",
    )


# trylast: syrupy records the collected tests in this same hook and expects
# them unfiltered. If it saw only the selected tests, it would report the
# snapshots of the deselected ones as unused and fail the run.
@pytest.hookimpl(trylast=True)
def pytest_collection_modifyitems(
    config: pytest.Config, items: list[pytest.Item]
) -> None:
    """Deselects the game/variant tests of games not named by --games.

    A game/variant test is one parametrized with both "game" and "variant_id".
    Other tests always run.
    """
    games = {game for game in config.getoption("--games").split(",") if game}
    if not games:
        return

    selected, deselected = [], []
    for item in items:
        callspec = getattr(item, "callspec", None)
        params = callspec.params if callspec else {}
        if "variant_id" in params and params.get("game") not in games:
            deselected.append(item)
        else:
            selected.append(item)

    if deselected:
        config.hook.pytest_deselected(items=deselected)
        items[:] = selected


@pytest.fixture(scope="session")
def gamesman_config() -> tuple[str, dict[str, str]]:
    """
    Determines the binary path and environment variables based on the GAMESMAN_PRESET.
    Defaults to release if the environment variable is not set.
    """
    preset = os.environ.get("GAMESMAN_PRESET", "release")

    # 1. Determine binary path
    if preset == "release":
        bin_path = "./bin/gamesman"
    else:
        bin_path = f"./build/{preset}/src/gamesman"

    # 2. Configure environment variables (e.g., TSAN_OPTIONS)
    env = os.environ.copy()
    if "tsan" in preset.lower():
        existing_tsan = env.get("TSAN_OPTIONS", "")
        # Prepend ignore_noninstrumented_modules=1 to prevent OpenMP false positives
        env["TSAN_OPTIONS"] = (
            f"ignore_noninstrumented_modules=1 {existing_tsan}".strip()
        )

    return bin_path, env


@pytest.fixture(scope="session")
def gamesman_bin(gamesman_config: tuple[str, dict[str, str]]) -> str:
    """
    Convenience fixture returning only the binary path.
    Used by test_interactive.py which doesn't need env vars (pexpect inherits them).
    """
    bin_path, _ = gamesman_config
    return bin_path
