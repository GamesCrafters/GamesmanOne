from flask import Flask, Response, jsonify
import psutil
import time
from datetime import datetime, timezone
import subprocess

app = Flask(__name__)

GAMESMAN_BIN = "bin/gamesman"

# Must be shorter than the 60 s that GamesCraftersUWAPI waits for a response.
COMMAND_TIMEOUT_S = 30

start_time = time.time()
_server_process = psutil.Process()

def error_response(message, status):
    return jsonify(error=message), status

def run_gamesman(command, *args):
    """Runs a gamesman command with arguments from a URL, which are untrusted."""
    # Game names, variant ids, and formal positions are all printable ASCII.
    if not all(arg.isascii() and arg.isprintable() for arg in args):
        return error_response("invalid character in the URL", 400)

    try:
        # Everything after "--" is an argument, even if it starts with "-".
        # Without it, a URL could set options such as --output, which overwrites
        # files.
        result = subprocess.run([GAMESMAN_BIN, command, "--", *args],
                                check=True, capture_output=True,
                                stdin=subprocess.DEVNULL,
                                encoding="utf-8", errors="replace",
                                timeout=COMMAND_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        return error_response("the command timed out", 504)
    except subprocess.CalledProcessError as e:
        # A negative code means that the command was ended by a signal, for
        # example because it crashed.
        return error_response(e.stderr, 400 if e.returncode > 0 else 500)

    return Response(result.stdout, mimetype="application/json")

@app.route("/<game_name>/<variant_id>/")
def getstart(game_name, variant_id):
    return run_gamesman("getstart", game_name, variant_id)

@app.route("/<game_name>/<variant_id>/<position>")
def query(game_name, variant_id, position):
    return run_gamesman("query", game_name, variant_id, position)

@app.route('/health')
def get_health():
    # Liveness only: answering at all means the server is up. Whether solved
    # data can be read is checked by the canaries in UWAPI's /health/.
    return {
        'status': 'ok',
        'uptimeSeconds': int(time.time() - start_time),
        'rssMb': round(_server_process.memory_info().rss / 2**20, 1),
        'timestamp': datetime.now(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
    }

if __name__ == "__main__":
    from waitress import serve
    serve(app, host="0.0.0.0", port=8084)
