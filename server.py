from flask import Flask
import psutil
import time
from datetime import datetime, timezone
import subprocess
import shlex

app = Flask(__name__)

start_time = time.time()
_server_process = psutil.Process()

def build_error_response(message):
    return "{ \"error\": \"" + message + "\" }"

def run_command(command):
    try:
        result = subprocess.run(shlex.split(command), check=True,
                                stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=True)
        return result.stdout
    except subprocess.CalledProcessError as e:
        return build_error_response(e.stderr)

@app.route("/<game_name>/<variant_id>/")
def getstart(game_name, variant_id):
    return run_command(f"bin/gamesman getstart {game_name} {variant_id}")

@app.route("/<game_name>/<variant_id>/<position>")
def query(game_name, variant_id, position):
    return run_command(f"bin/gamesman query -- {game_name} {variant_id} {position}")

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
