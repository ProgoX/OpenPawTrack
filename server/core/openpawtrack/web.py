# SPDX-License-Identifier: AGPL-3.0-only
"""Minimal HTTP server: static single-page UI + JSON API (decision D-24).

All URLs are relative so the UI works behind Home Assistant ingress.
"""

from __future__ import annotations

import json
import logging
import threading
import time
from dataclasses import asdict
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from importlib import resources
from urllib.parse import parse_qs, urlparse

from .core import Core, fmt_id

log = logging.getLogger(__name__)


_CTYPES = {"html": "text/html; charset=utf-8", "js": "text/javascript", "css": "text/css",
           "png": "image/png", "svg": "image/svg+xml"}


def _parse_id(s: str) -> int:
    s = s.strip().lower().removeprefix("0x")
    if not s or len(s) > 8:
        raise ValueError("device id must be 1-8 hex digits")
    return int(s, 16)


class _Server(ThreadingHTTPServer):
    daemon_threads = True
    allowed: set[str] = set()

    def verify_request(self, request, client_address) -> bool:
        if self.allowed and client_address[0] not in self.allowed:
            log.warning("web: refused connection from %s", client_address[0])
            return False
        return True


def make_handler(core: Core, on_change, receiver_status):
    class Handler(BaseHTTPRequestHandler):
        server_version = "OpenPawTrack"

        def log_message(self, fmt, *args):  # route to logging
            log.debug("web: " + fmt, *args)

        def _send(self, code: int, body, ctype="application/json"):
            data = body if isinstance(body, bytes) else json.dumps(body).encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def _json_body(self) -> dict:
            n = int(self.headers.get("Content-Length") or 0)
            return json.loads(self.rfile.read(n) or b"{}") if n else {}

        def _static(self, rel: str):
            parts = rel.split("/")
            if not rel or any(x in ("", ".", "..") or x.startswith(".") for x in parts):
                return self._send(404, {"error": "not found"})
            node = resources.files("openpawtrack.static")
            for x in parts:
                node = node.joinpath(x)
            if not node.is_file() or parts[-1] == "__init__.py":
                return self._send(404, {"error": "not found"})
            ext = parts[-1].rsplit(".", 1)[-1]
            return self._send(200, node.read_bytes(), _CTYPES.get(ext, "application/octet-stream"))

        def do_GET(self):
            u = urlparse(self.path)
            path = u.path
            q = parse_qs(u.query)
            if path in ("/", "/index.html"):
                path = "/static/index.html"
            if path.startswith("/static/"):
                return self._static(path[len("/static/"):])
            if path == "/api/state":
                animals, devices = core.all_states()
                return self._send(200, {
                    "now": int(time.time()), "receiver": receiver_status(),
                    "animals": [asdict(a) | {"active_device": fmt_id(a.active_device)
                                             if a.active_device is not None else None} for a in animals],
                    "devices": [asdict(d) | {"device_id": fmt_id(d.device_id)} for d in devices],
                })
            if path == "/api/track":
                try:
                    animal_id = int(q["animal_id"][0])
                    hours = float(q.get("hours", ["24"])[0])
                except (KeyError, ValueError):
                    return self._send(400, {"error": "animal_id required"})
                return self._send(200, core.track(animal_id, int(time.time() - hours * 3600)))
            return self._send(404, {"error": "not found"})

        def do_POST(self):
            u = urlparse(self.path)
            path = u.path
            if path == "/api/devices":
                try:
                    b = self._json_body()
                    device_id = _parse_id(str(b.get("device_id", "")))
                    name = str(b.get("name", "")).strip() or fmt_id(device_id)
                    animal = str(b.get("animal", "")).strip() or None
                except (ValueError, json.JSONDecodeError) as exc:
                    return self._send(400, {"error": str(exc)})
                key = core.db.add_device(device_id, name, animal)
                on_change()
                log.info("device %s registered (%s, animal %s)", fmt_id(device_id), name, animal)
                # The key is shown exactly once; it is never returned by any GET.
                return self._send(200, {"device_id": fmt_id(device_id), "key": key.hex(),
                                        "shell_command": f"opt key {key.hex()}"})
            if path == "/api/search":
                try:
                    b = self._json_body()
                    animal_id, on = int(b["animal_id"]), bool(b["on"])
                except (KeyError, TypeError, ValueError):
                    return self._send(400, {"error": "animal_id and on required"})
                if not core.set_search(animal_id, on):
                    return self._send(409, {"error": "no tracker for this animal"})
                return self._send(200, {"ok": True})
            if path == "/api/locate":
                try:
                    animal_id = int(self._json_body()["animal_id"])
                except (KeyError, TypeError, ValueError):
                    return self._send(400, {"error": "animal_id required"})
                if not core.locate(animal_id):
                    return self._send(409, {"error": "no tracker for this animal, or a search is running"})
                return self._send(200, {"ok": True})
            return self._send(404, {"error": "not found"})

        def do_DELETE(self):
            u = urlparse(self.path)
            path = u.path
            if path.startswith("/api/devices/"):
                try:
                    device_id = _parse_id(path.rsplit("/", 1)[-1])
                except ValueError as exc:
                    return self._send(400, {"error": str(exc)})
                core.db.remove_device(device_id)
                on_change()
                return self._send(200, {"ok": True})
            return self._send(404, {"error": "not found"})

    return Handler


class WebServer:
    def __init__(self, host: str, port: int, core: Core, on_change, receiver_status,
                 allowed_ips: list[str] | None = None):
        self.httpd = _Server((host, port), make_handler(core, on_change, receiver_status))
        self.httpd.allowed = set(allowed_ips or [])
        self.thread = threading.Thread(target=self.httpd.serve_forever, daemon=True, name="web")

    def start(self):
        self.thread.start()
        log.info("web UI on http://%s:%d/", *self.httpd.server_address[:2])

    def stop(self):
        self.httpd.shutdown()
