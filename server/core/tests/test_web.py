# SPDX-License-Identifier: AGPL-3.0-only
import json
import pathlib
import sys
import urllib.request

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from openpawtrack.core import Core  # noqa: E402
from openpawtrack.db import Database  # noqa: E402
from openpawtrack.web import WebServer  # noqa: E402


def _req(base, path, method="GET", body=None):
    r = urllib.request.Request(base + path, method=method,
                               data=json.dumps(body).encode() if body is not None else None,
                               headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(r) as resp:
            return resp.status, resp.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()


def test_api_roundtrip():
    db = Database(":memory:")
    ws = WebServer("127.0.0.1", 0, Core(db), lambda: None, lambda: "ok")
    ws.start()
    base = f"http://127.0.0.1:{ws.httpd.server_address[1]}/"
    try:
        code, body = _req(base, "api/devices", "POST", {"device_id": "0x1A2B", "name": "A", "animal": "Minka"})
        j = json.loads(body)
        assert code == 200 and len(j["key"]) == 32 and j["shell_command"].startswith("opt key ")
        code, body = _req(base, "api/state")
        st = json.loads(body)
        assert st["devices"][0]["device_id"] == "00001a2b"
        assert "key" not in json.dumps(st)            # keys never leave via GET
        assert _req(base, "api/devices", "POST", {"device_id": "xyz"})[0] == 400
        assert _req(base, "static/../db.py")[0] == 404
        assert _req(base, "")[0] == 200
        assert _req(base, "static/leaflet/leaflet.js")[0] == 200
        assert _req(base, "api/devices/1a2b", "DELETE")[0] == 200
        assert json.loads(_req(base, "api/state")[1])["devices"] == []
    finally:
        ws.stop()


def test_allowed_ips_blocks_others():
    db = Database(":memory:")
    ws = WebServer("127.0.0.1", 0, Core(db), lambda: None, lambda: "ok", allowed_ips=["172.30.32.2"])
    ws.start()
    try:
        import pytest
        with pytest.raises(Exception):
            _req(f"http://127.0.0.1:{ws.httpd.server_address[1]}/", "api/state")
    finally:
        ws.stop()


def test_addon_config(monkeypatch):
    from openpawtrack.ha_addon import build_config
    monkeypatch.delenv("SUPERVISOR_TOKEN", raising=False)
    cfg = build_config({"serial_port": "/dev/ttyUSB0", "simulate": False, "log_level": "debug"})
    assert cfg.serial_port == "/dev/ttyUSB0" and cfg.db_path == "/data/openpawtrack.db"
    assert "172.30.32.2" in cfg.web_allowed_ips and not cfg.mqtt.enabled
    assert len(cfg.rui3_init) > 5
