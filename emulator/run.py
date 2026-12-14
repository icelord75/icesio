#!/usr/bin/env python3
"""Serve the iCESIO emulator with a C model or a compiled PIC16 HEX."""
import argparse
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
from pathlib import Path
import subprocess
import tempfile

from pic import PicModel, find_mdb

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent / "icesio.X"
MODULES = ("clock", "mode", "keytest", "lcd", "buttons", "keypad", "i2c", "led", "backlight", "app", "rtc", "alarm", "alarmui", "stopwatch", "timer", "timerui")


def build(path):
    subprocess.run([
        "gcc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-DICESIO_KEYTEST",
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
        elif self.path == "/segments":
            self.respond((HERE / "segments.html").read_bytes(), "text/html; charset=utf-8")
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
        try:
            self.server.state = self.server.model.tick(*data)
        except OSError as error:
            print(error, flush=True)
            self.send_error(500, "Model stopped. Check the terminal.")
            return
        self.respond(self.server.state, "application/json")

    def log_message(self, *_):
        pass


class CModel:
    def __init__(self, executable, eeprom):
        self.process = subprocess.Popen([executable, eeprom], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE)
        self.state = self.process.stdout.readline()
        if not self.state:
            self.close()
            raise OSError("C model failed to initialise")

    def tick(self, count, buttons, keys):
        self.process.stdin.write(f"{count} {buttons} {keys}\n".encode())
        self.process.stdin.flush()
        state = self.process.stdout.readline()
        if not state:
            raise OSError("C model exited")
        return state

    def close(self):
        self.process.stdin.close()
        self.process.wait()
        self.process.stdout.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--firmware", type=Path, help="execute an XC8 Intel HEX in MPLAB SIM")
    parser.add_argument("--mdb", type=Path, help="path to the MPLAB X mdb.sh launcher")
    parser.add_argument("--eeprom", type=Path,
                        default=Path.home() / ".local/state/icesio-emulator/eeprom.bin")
    args = parser.parse_args()
    if args.firmware:
        if args.firmware.suffix.lower() != ".hex" or not args.firmware.is_file():
            parser.error("--firmware must be an existing .hex file")
        executable = args.mdb.expanduser().resolve() if args.mdb else find_mdb()
        if not executable:
            parser.error("MPLAB X mdb.sh not found; use --mdb to specify its path")

    with tempfile.TemporaryDirectory(prefix="icesio-sim-") as temp:
        directory = Path(temp)
        with HTTPServer(("127.0.0.1", args.port), Handler) as server:
            if args.firmware:
                server.model = PicModel(executable, directory, args.firmware, FIRMWARE / "lcd.c")
                backend = f"PIC16F19197 · {args.firmware.name}"
            else:
                eeprom = args.eeprom.expanduser().resolve()
                eeprom.parent.mkdir(parents=True, exist_ok=True)
                model_path = directory / "model"
                build(model_path)
                server.model = CModel(model_path, eeprom)
                backend = "C model"
            server.state = server.model.state
            print(f"iCESIO emulator 0.2.1 ({backend})  http://127.0.0.1:{server.server_port}/",
                  flush=True)
            try:
                server.serve_forever()
            except KeyboardInterrupt:
                pass
            finally:
                server.model.close()


if __name__ == "__main__":
    main()
