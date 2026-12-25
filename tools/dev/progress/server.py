"""Serves the progress page to this computer. tools/dev/check starts it."""
from __future__ import annotations

import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import common

QUIT_AFTER = 3600
HERE = Path(__file__).resolve().parent


def source_state() -> list:
    """Changes when the server's own files do, or disappear with their worktree."""
    state = []
    for name in ("server.py", "common.py", "page.html"):
        try:
            state.append((HERE / name).stat().st_mtime_ns)
        except OSError:
            state.append(None)
    return state


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, port: int, folder: Path):
        super().__init__(("127.0.0.1", port), Handler)
        self.folder = folder
        self.page = (HERE / "page.html").read_bytes()
        self.last_used = time.time()
        # Any other name in a request means a web page elsewhere was pointed at this address.
        self.hosts = {f"{name}:{self.server_port}" for name in ("localhost", "127.0.0.1")}


class Handler(BaseHTTPRequestHandler):
    server: Server

    def do_GET(self) -> None:
        if self.headers.get("Host") not in self.server.hosts:
            self.send_error(403)
            return
        self.server.last_used = time.time()
        if self.path == "/":
            self.reply("text/html; charset=utf-8", self.server.page)
        elif self.path == "/api/runs":
            now = time.time()
            body = {"now": now, "runs": common.visible_runs(self.server.folder, now)}
            self.reply("application/json", json.dumps(body).encode())
        else:
            self.send_error(404)

    def reply(self, kind: str, body: bytes) -> None:
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header(common.SERVER_HEADER, "1")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        pass


def quit_when_done(server: Server) -> None:
    """An hour without a run or an open page, or newer files: the next run starts a new server."""
    source = source_state()
    while source_state() == source:
        runs = common.visible_runs(server.folder)
        if any(run["status"] == "running" for run in runs):
            server.last_used = time.time()
        if time.time() - server.last_used > QUIT_AFTER:
            break
        time.sleep(5)
    server.shutdown()


if __name__ == "__main__":
    server = Server(common.port(), common.records_dir())
    threading.Thread(target=quit_when_done, args=(server,), daemon=True).start()
    server.serve_forever()
