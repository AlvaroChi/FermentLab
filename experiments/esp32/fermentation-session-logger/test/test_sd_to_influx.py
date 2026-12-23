"""Il CSV scritto dalla scheda arriva intero a un finto InfluxDB."""
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

received = []


class Influx(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"])).decode()
        received.append((self.path, self.headers["Authorization"], body))
        self.send_response(204)
        self.end_headers()


server = HTTPServer(("127.0.0.1", 0), Influx)
threading.Thread(target=server.serve_forever, daemon=True).start()
script = Path(__file__).resolve().parents[4] / "tools" / "sd_to_influx.py"
run = subprocess.run(
    [sys.executable, str(script), sys.argv[1], "--token", "T",
     "--url", f"http://127.0.0.1:{server.server_port}"],
    capture_output=True, text=True,
)
assert run.returncode == 0, run.stdout + run.stderr
(path, auth, body), = received
lines = body.split("\n")
assert auth == "Token T" and "precision=s" in path and "bucket=fermentlab" in path
assert len(lines) == 5, body  # ricetta + 4 misure, la riga tagliata no
tags = "device_id=ESP32-ABC,session_id=20261223-121005-ESP32-ABC-V2,vessel_id=vessel-2"
assert lines[0].startswith(f"session_start,{tags} ") and lines[0].endswith(" 1798024205")
assert 'flours_summary="=Caputo, perché no"' in lines[0], lines[0]
assert "yeast_pct=0.200" in lines[0] and "autolyse_min=30.000" in lines[0]
assert lines[1] == (
    f"fermentation_measurement,{tags} sequence=0i,elapsed_ms=10000i,"
    "dough_height_mm=41.250,temperature_dough_c=21.500,temperature_ambient_c=-1.250,"
    "humidity_pct=48.000,distance_mm=106.750 1798024215"
), lines[1]
assert "temperature_ambient_c" not in lines[3]
print("CSV -> InfluxDB: OK")
