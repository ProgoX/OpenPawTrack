# SPDX-License-Identifier: AGPL-3.0-only
"""Entry point inside the Home Assistant add-on container."""

from __future__ import annotations

import json
import logging
import os
import urllib.request

from .app import App
from .config import Config, MqttConfig

log = logging.getLogger("openpawtrack.addon")
INGRESS_IP = "172.30.32.2"


def supervisor_mqtt() -> MqttConfig | None:
    token = os.environ.get("SUPERVISOR_TOKEN")
    if not token:
        return None
    req = urllib.request.Request("http://supervisor/services/mqtt",
                                 headers={"Authorization": f"Bearer {token}"})
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            d = json.load(r)["data"]
    except Exception as exc:
        log.warning("no MQTT service from the Supervisor (%s); MQTT disabled", exc)
        return None
    return MqttConfig(enabled=True, host=d["host"], port=int(d["port"]),
                      username=d.get("username", ""), password=d.get("password", ""))


def build_config(options: dict) -> Config:
    cfg = Config.from_dict({
        "db_path": "/data/openpawtrack.db",
        "serial_port": "sim" if options.get("simulate") else (options.get("serial_port") or "sim"),
        "log_level": options.get("log_level", "info"),
        "rui3_init": [c for c in options.get("rui3_init") or [] if c],
        "web_host": "0.0.0.0",
        "web_port": 8099,
        "web_allowed_ips": [INGRESS_IP, "127.0.0.1"],
    })
    cfg.mqtt = supervisor_mqtt() or MqttConfig(enabled=False)
    return cfg


def main() -> None:
    with open("/data/options.json") as f:
        options = json.load(f)
    cfg = build_config(options)
    logging.basicConfig(level=getattr(logging, cfg.log_level.upper(), logging.INFO),
                        format="%(asctime)s %(levelname)-7s %(name)s: %(message)s")
    if not options.get("simulate") and not options.get("serial_port"):
        log.warning("no serial port configured: running the simulator")
    App(cfg).run()


if __name__ == "__main__":
    main()
