#!/usr/bin/env python3
"""Build the C model and serve the iCESIO emulator on localhost."""
import argparse
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent / "icesio.X"
MODULES = ("clock", "mode", "keytest", "lcd", "buttons", "keypad")


def build(path):
    subprocess.run([
        "gcc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
        "-I", HERE, "-I", FIRMWARE, HERE / "model.c",
        *(FIRMWARE / (name + ".c") for name in MODULES), "-o", path,
    ], check=True)


class Handler(BaseHTTPRequestHandler):
    def handle_one_request(self):
        self.connection.settimeout(5)
        super().handle_one_request()

    def local_host(self):
        if self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}":
            return True
        self.send_error(403)
        return False

    def respond(self, body, content_type):
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if not self.local_host():
            return
        if self.path == "/":
            self.respond((HERE / "watch.html").read_bytes(), "text/html; charset=utf-8")
        elif self.path == "/state":
            self.respond(self.server.state, "application/json")
        else:
            self.send_error(404)

    def do_POST(self):
        if not self.local_host():
            return
        if self.path != "/tick":
            self.send_error(404)
            return
        if self.headers.get("Content-Type") != "application/json":
            self.send_error(415)
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 120:
                raise ValueError
            data = json.loads(self.rfile.read(length))
            if not isinstance(data, list) or len(data) != 3:
                raise ValueError
            if not all(type(value) is int and 0 <= value <= limit
                       for value, limit in zip(data, (600, 3, 65535))):
                raise ValueError
        except (ValueError, TimeoutError):
            self.send_error(400)
            return
        model = self.server.model
        try:
            model.stdin.write(("%d %d %d\n" % tuple(data)).encode())
            model.stdin.flush()
            state = model.stdout.readline()
            if not state:
                raise OSError("model exited")
        except OSError:
            self.send_error(500, "Model stopped. Check the terminal.")
            return
        self.server.state = state
        self.respond(state, "application/json")

    def log_message(self, *_):
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--eeprom", type=Path,
                        default=Path.home() / ".local/state/icesio-emulator/eeprom.bin")
    args = parser.parse_args()
    args.eeprom = args.eeprom.expanduser().resolve()
    args.eeprom.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="icesio-sim-") as temp:
        model_path = Path(temp) / "model"
        build(model_path)
        with HTTPServer(("127.0.0.1", args.port), Handler) as server:
            with subprocess.Popen([model_path, args.eeprom], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE) as model:
                server.model = model
                server.state = model.stdout.readline()
                if not server.state:
                    raise RuntimeError("Model failed to initialise")
                print(f"iCESIO emulator 0.1.0  http://127.0.0.1:{server.server_port}/",
                      flush=True)
                try:
                    server.serve_forever()
                except KeyboardInterrupt:
                    pass
                finally:
                    model.stdin.close()


if __name__ == "__main__":
    main()
