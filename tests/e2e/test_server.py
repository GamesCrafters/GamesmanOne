"""GamesmanOne Web Server E2E Test Script
Tests that server.py handles untrusted URLs safely, and returns both results and
errors in JSON.

Requests are sent with Flask's test client, so no port is opened. The server
runs the real gamesman binary, except in the tests that need a command to hang
or crash. No solved database is needed.

Usage in root project directory:
    GAMESMAN_PRESET=<cmake_preset> pytest tests/e2e/test_server.py -v
"""

import sys
from pathlib import Path
from urllib.parse import quote

import pytest
from flask.testing import FlaskClient

PROJECT_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PROJECT_ROOT))

import server  # noqa: E402


@pytest.fixture
def client(
    gamesman_bin: str, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> FlaskClient:
    """
    Returns a client for a server that runs in an empty temporary directory, so
    that nothing a request does can reach the project directory.
    """
    monkeypatch.setattr(server, "GAMESMAN_BIN", str(PROJECT_ROOT / gamesman_bin))
    monkeypatch.chdir(tmp_path)
    return server.app.test_client()


def use_script(monkeypatch: pytest.MonkeyPatch, path: Path, command: str) -> None:
    """Makes the server run a shell script containing `command` as gamesman."""
    path.write_text(f"#!/bin/sh\n{command}\n")
    path.chmod(0o755)
    monkeypatch.setattr(server, "GAMESMAN_BIN", str(path))


# ============================ Successful requests =============================


def test_getstart_returns_start_position(client: FlaskClient) -> None:
    """Verifies that a URL without a position returns the initial position."""
    response = client.get("/mtttier/0/")

    assert response.status_code == 200
    assert response.mimetype == "application/json"
    assert response.json == {
        "position": "---------",
        "autoguiPosition": "1_---------",
    }


def test_query_returns_requested_position(client: FlaskClient) -> None:
    """Verifies that a URL with a position returns that position's data."""
    response = client.get("/mtttier/0/x---o----")

    assert response.status_code == 200
    assert response.mimetype == "application/json"
    assert response.json["position"] == "x---o----"


# =============================== Untrusted URLs ===============================


@pytest.mark.parametrize(
    "url",
    [
        # Every part of the URL of both routes.
        "/--output=injected/mtttier/",
        "/mtttier/--output=injected/",
        "/--output=injected/mtttier/0",
        "/mtttier/--output=injected/0",
        "/mtttier/0/--output=injected",
        # Other ways to write an option.
        "/--out=injected/mtttier/",
        "/-oinjected/mtttier/",
        "/-o%20injected/mtttier/",
    ],
)
def test_options_in_url_have_no_effect(
    client: FlaskClient, tmp_path: Path, url: str
) -> None:
    """Verifies that gamesman doesn't read any part of the URL as an option."""
    client.get(url)

    assert not (tmp_path / "injected").exists()


@pytest.mark.parametrize("character", ["\0", "\n", "\f", "\x7f", "é"])
@pytest.mark.parametrize(
    "url", ["/a{}/0/", "/a/0{}/", "/a{}/0/x", "/a/0{}/x", "/a/0/x{}"]
)
def test_invalid_character_is_rejected(
    client: FlaskClient, monkeypatch: pytest.MonkeyPatch, url: str, character: str
) -> None:
    """
    Verifies that a URL with a character other than printable ASCII is rejected
    without running gamesman.
    """
    # Running this binary raises an exception, which would give status 500.
    monkeypatch.setattr(server, "GAMESMAN_BIN", "/nonexistent")

    response = client.get(url.format(quote(character)))

    assert response.status_code == 400
    assert "error" in response.json


# =================================== Errors ===================================


@pytest.mark.parametrize(
    "game", ["nosuch", "no such", "it's", 'a"b', "a\\b", "<img src=x>"]
)
def test_unknown_game_is_reported_in_json(client: FlaskClient, game: str) -> None:
    """
    Verifies that an unknown game gives an error in valid JSON, which repeats the
    name exactly and isn't served as HTML.
    """
    response = client.get(f"/{quote(game)}/0/")

    assert response.status_code == 400
    assert response.mimetype == "application/json"
    assert f"[{game}]" in response.json["error"]


def test_illegal_position_is_reported(client: FlaskClient) -> None:
    """Verifies that a position the game rejects gives an error."""
    response = client.get("/mtttier/0/x")

    assert response.status_code == 400
    assert "illegal position" in response.json["error"]


def test_crash_is_reported(
    client: FlaskClient, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    """Verifies that a command ended by a signal is reported as a server error."""
    use_script(monkeypatch, tmp_path / "crash.sh", "kill -KILL $$")

    response = client.get("/mtttier/0/")

    assert response.status_code == 500
    assert "error" in response.json


def test_timeout_is_reported(
    client: FlaskClient, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    """Verifies that a command that takes too long is stopped and reported."""
    use_script(monkeypatch, tmp_path / "hang.sh", "exec sleep 60")
    monkeypatch.setattr(server, "COMMAND_TIMEOUT_S", 0.2)

    response = client.get("/mtttier/0/")

    assert response.status_code == 504
    assert "error" in response.json
