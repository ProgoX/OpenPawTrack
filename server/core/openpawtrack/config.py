# SPDX-License-Identifier: AGPL-3.0-only
"""Configuration, loaded from a JSON file (the HA add-on passes /data/options.json)."""

from __future__ import annotations

import json
from dataclasses import dataclass, field, fields
from pathlib import Path

# RUI3 AT commands that put a RAK3172 into LoRa P2P receive mode with the
# parameters of protocol.md §2. Each line is sent once at start-up.
DEFAULT_RUI3_INIT = [
    "AT",
    "AT+NWM=0",          # P2P mode (the module may reboot once when switching)
    "AT+PRECV=0",        # stop receiving before changing parameters
    "AT+PFREQ=869525000",
    "AT+PSF=9",
    "AT+PBW=125",
    "AT+PCR=0",          # coding rate 4/5
    "AT+PPL=8",          # preamble length
    "AT+PTP=14",         # TX power (only used for downlinks, later)
    "AT+SYNCWORD=1424",  # LoRa private sync word (0x12)
    "AT+IQINVER=0",      # uplinks use normal IQ
    "AT+PRECV=65534",    # continuous receive
]


@dataclass
class MqttConfig:
    enabled: bool = True
    host: str = "localhost"
    port: int = 1883
    username: str = ""
    password: str = ""
    base_topic: str = "openpawtrack"
    discovery_prefix: str = "homeassistant"


@dataclass
class Config:
    db_path: str = "openpawtrack.db"
    serial_port: str = "/dev/ttyUSB0"      # "sim" starts the built-in simulator
    serial_baud: int = 115200
    receiver_id: str = "home"
    rui3_init: list[str] = field(default_factory=lambda: list(DEFAULT_RUI3_INIT))
    web_host: str = "0.0.0.0"
    web_port: int = 8099
    web_allowed_ips: list[str] = field(default_factory=list)   # empty = everyone
    stale_after_s: int = 1800
    sim_interval_s: int = 15
    sim_home_lat: float = 48.137154
    sim_home_lon: float = 11.576124
    log_level: str = "INFO"
    mqtt: MqttConfig = field(default_factory=MqttConfig)

    @classmethod
    def from_dict(cls, d: dict) -> "Config":
        known = {f.name for f in fields(cls)}
        kw = {k: v for k, v in d.items() if k in known and k != "mqtt"}
        cfg = cls(**kw)
        m = d.get("mqtt") or {}
        mk = {f.name for f in fields(MqttConfig)}
        cfg.mqtt = MqttConfig(**{k: v for k, v in m.items() if k in mk})
        if not cfg.rui3_init:
            cfg.rui3_init = list(DEFAULT_RUI3_INIT)
        return cfg

    @classmethod
    def load(cls, path: str | None) -> "Config":
        if not path:
            return cls()
        return cls.from_dict(json.loads(Path(path).read_text()))
