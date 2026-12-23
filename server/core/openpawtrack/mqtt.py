# SPDX-License-Identifier: AGPL-3.0-only
"""MQTT publishing and Home Assistant MQTT discovery."""

from __future__ import annotations

import json
import logging
import re
from dataclasses import asdict
from datetime import datetime, timezone

from .config import MqttConfig
from .core import AnimalState, DeviceState, fmt_id

log = logging.getLogger(__name__)


def iso(t: int | None) -> str | None:
    return datetime.fromtimestamp(t, timezone.utc).isoformat() if t else None


def slug(name: str) -> str:
    return re.sub(r"[^a-z0-9_]+", "_", name.lower()).strip("_") or "animal"


class Publisher:
    def __init__(self, cfg: MqttConfig, version: str):
        self.cfg, self.version = cfg, version
        self.client = None
        self._announced: set[str] = set()
        self.base = cfg.base_topic.rstrip("/")
        self.receiver_id = "home"
        self.receiver_status = "starting"
        self.on_search = None          # called with (animal_id, on)
        self.on_locate = None          # called with (animal_id)
        self._animal_ids: dict[str, int] = {}

    # ------------------------------------------------------------------
    def start(self, core) -> None:
        if not self.cfg.enabled:
            log.info("MQTT disabled")
            return
        import paho.mqtt.client as mqtt
        c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="openpawtrack-core")
        if self.cfg.username:
            c.username_pw_set(self.cfg.username, self.cfg.password)
        c.will_set(f"{self.base}/status", "offline", retain=True)

        def on_connect(client, userdata, flags, reason_code, properties):
            log.info("MQTT connected to %s:%d (%s)", self.cfg.host, self.cfg.port, reason_code)
            client.publish(f"{self.base}/status", "online", retain=True)
            self._announced.clear()
            animals, devices = core.all_states()
            for d in devices:
                self.publish_device(d)
            for a in animals:
                self.publish_animal(a)
            self.publish_receiver(self.receiver_status)
            client.subscribe(f"{self.base}/animal/+/search/set")
            client.subscribe(f"{self.base}/animal/+/locate/set")

        def on_message(client, userdata, msg):
            if msg.retain:  # an old command must not start a search
                return
            if msg.topic.endswith("/locate/set"):
                self.handle_locate(msg.topic)
            else:
                self.handle_search(msg.topic, msg.payload.decode(errors="replace"))

        c.on_connect = on_connect
        c.on_message = on_message
        c.reconnect_delay_set(2, 60)
        c.connect_async(self.cfg.host, self.cfg.port, keepalive=60)
        c.loop_start()
        self.client = c

    def stop(self) -> None:
        if self.client:
            self.client.publish(f"{self.base}/status", "offline", retain=True)
            self.client.loop_stop()
            self.client.disconnect()

    def handle_search(self, topic: str, payload: str) -> None:
        animal_id = self._animal_ids.get(topic.split("/")[-3])
        if animal_id is not None and self.on_search and payload in ("ON", "OFF"):
            self.on_search(animal_id, payload == "ON")

    def handle_locate(self, topic: str) -> None:
        animal_id = self._animal_ids.get(topic.split("/")[-3])
        if animal_id is not None and self.on_locate:
            self.on_locate(animal_id)

    def _pub(self, topic: str, payload, retain: bool = True) -> None:
        if self.client is None:
            return
        if not isinstance(payload, str):
            payload = json.dumps(payload)
        self.client.publish(topic, payload, retain=retain)

    # ------------------------------------------------------------------
    def _ha_device(self, ident: str, name: str, model: str) -> dict:
        return {"identifiers": [ident], "name": name, "manufacturer": "OpenPawTrack",
                "model": model, "sw_version": self.version}

    def publish_receiver(self, status: str) -> None:
        """A problem is everything except receiving; "starting" is not one yet."""
        self.receiver_status = status
        rid = slug(self.receiver_id)
        state_t = f"{self.base}/receiver/{rid}/state"
        if f"receiver:{rid}" not in self._announced:
            self._pub(f"{self.cfg.discovery_prefix}/binary_sensor/openpawtrack_receiver_{rid}_problem/config", {
                "name": "Problem", "unique_id": f"openpawtrack_receiver_{rid}_problem",
                "device_class": "problem", "state_topic": state_t,
                "value_template": "{{ 'ON' if value_json.problem else 'OFF' }}",
                "json_attributes_topic": state_t,
                "device": self._ha_device(f"openpawtrack_receiver_{rid}", f"Receiver {self.receiver_id}",
                                          "Receiver (RAK3172)"),
                "availability_topic": f"{self.base}/status"})
            self._announced.add(f"receiver:{rid}")
        self._pub(state_t, {"status": status,
                            "problem": status not in ("starting", "receiving", "simulating")})

    def _announce_animal(self, a: AnimalState) -> None:
        self._animal_ids[slug(a.name)] = a.animal_id
        key = f"animal:{a.animal_id}"
        if key in self._announced:
            return
        s = slug(a.name)
        dp = self.cfg.discovery_prefix
        state_t = f"{self.base}/animal/{s}/state"
        dev = self._ha_device(f"openpawtrack_animal_{a.animal_id}", a.name, "Animal")
        avail = {"availability_topic": f"{self.base}/status"}
        self._pub(f"{dp}/device_tracker/openpawtrack_{s}/config", {
            "name": None, "unique_id": f"openpawtrack_{s}_tracker", "object_id": f"openpawtrack_{s}",
            "json_attributes_topic": state_t, "source_type": "gps", "icon": "mdi:cat",
            "device": dev, **avail})
        self._pub(f"{dp}/sensor/openpawtrack_{s}_active/config", {
            "name": "Active tracker", "unique_id": f"openpawtrack_{s}_active",
            "state_topic": state_t, "value_template": "{{ value_json.active_device or 'none' }}",
            "icon": "mdi:swap-horizontal", "device": dev, **avail})
        self._pub(f"{dp}/sensor/openpawtrack_{s}_last_fix/config", {
            "name": "Last fix", "unique_id": f"openpawtrack_{s}_last_fix", "device_class": "timestamp",
            "state_topic": state_t, "value_template": "{{ value_json.last_fix }}", "device": dev, **avail})
        self._pub(f"{dp}/sensor/openpawtrack_{s}_last_motion/config", {
            "name": "Last motion", "unique_id": f"openpawtrack_{s}_last_motion", "device_class": "timestamp",
            "state_topic": state_t, "value_template": "{{ value_json.last_motion }}",
            "icon": "mdi:motion-sensor", "device": dev, **avail})
        self._pub(f"{dp}/sensor/openpawtrack_{s}_mode/config", {
            "name": "Mode", "unique_id": f"openpawtrack_{s}_mode", "device_class": "enum",
            "options": ["active", "resting", "charging", "searching"], "state_topic": state_t,
            "value_template": "{{ value_json.mode }}", "icon": "mdi:cat", "device": dev, **avail})
        self._pub(f"{dp}/sensor/openpawtrack_{s}_active_today/config", {
            "name": "Active today", "unique_id": f"openpawtrack_{s}_active_today", "device_class": "duration",
            "unit_of_measurement": "min", "state_class": "total_increasing", "state_topic": state_t,
            "value_template": "{{ value_json.active_today_min }}", "icon": "mdi:run", "device": dev, **avail})
        self._pub(f"{dp}/switch/openpawtrack_{s}_search/config", {
            "name": "Search mode", "unique_id": f"openpawtrack_{s}_search", "icon": "mdi:magnify",
            "command_topic": f"{self.base}/animal/{s}/search/set", "state_topic": state_t,
            "value_template": "{{ 'ON' if value_json.search in ('starting', 'active') else 'OFF' }}",
            "device": dev, **avail})
        self._pub(f"{dp}/sensor/openpawtrack_{s}_search_status/config", {
            "name": "Search status", "unique_id": f"openpawtrack_{s}_search_status", "device_class": "enum",
            "options": ["idle", "starting", "active", "stopping", "failed", "rejected"], "state_topic": state_t,
            "value_template": "{{ value_json.search }}", "icon": "mdi:magnify", "device": dev, **avail})
        self._pub(f"{dp}/button/openpawtrack_{s}_locate/config", {
            "name": "Locate now", "unique_id": f"openpawtrack_{s}_locate", "icon": "mdi:crosshairs-gps",
            "command_topic": f"{self.base}/animal/{s}/locate/set", "payload_press": "PRESS",
            "device": dev, **avail})
        self._pub(f"{dp}/sensor/openpawtrack_{s}_locate_status/config", {
            "name": "Locate status", "unique_id": f"openpawtrack_{s}_locate_status", "device_class": "enum",
            "options": ["idle", "locating", "updated", "no_fix", "failed", "rejected"], "state_topic": state_t,
            "value_template": "{{ value_json.locate }}", "icon": "mdi:crosshairs-gps", "device": dev, **avail})
        self._announced.add(key)

    def publish_animal(self, a: AnimalState) -> None:
        self._announce_animal(a)
        payload = {
            "latitude": a.lat, "longitude": a.lon, "gps_accuracy": a.hacc_m,
            "active_device": fmt_id(a.active_device) if a.active_device is not None else None,
            "conflict": a.conflict, "stale": a.stale, "home": a.home,
            "last_fix": iso(a.fix_time), "last_motion": iso(a.still_since), "mode": a.mode,
            "active_today_min": round(a.active_today_s / 60), "search": a.search, "locate": a.locate,
        }
        if a.lat is None:  # HA needs coordinates; leave the old position in place
            payload = {k: v for k, v in payload.items() if k not in ("latitude", "longitude", "gps_accuracy")}
        self._pub(f"{self.base}/animal/{slug(a.name)}/state", payload)

    def _announce_device(self, d: DeviceState) -> None:
        key = f"device:{d.device_id}"
        if key in self._announced:
            return
        did = fmt_id(d.device_id)
        dp = self.cfg.discovery_prefix
        state_t = f"{self.base}/device/{did}/state"
        dev = self._ha_device(f"openpawtrack_device_{did}", f"Tracker {d.name}", "Tracker (WisBlock)")
        avail = {"availability_topic": f"{self.base}/status"}
        sensors = [
            ("battery", "Battery", "battery", "%", "{{ value_json.batt_pct }}", "measurement"),
            ("voltage", "Battery voltage", "voltage", "mV", "{{ value_json.batt_mv }}", "measurement"),
            ("temperature", "Temperature", "temperature", "°C", "{{ value_json.temp_c }}", "measurement"),
            ("rssi", "Signal strength", "signal_strength", "dBm", "{{ value_json.rssi }}", "measurement"),
            ("last_seen", "Last seen", "timestamp", None, "{{ value_json.last_seen }}", None),
            ("temp_at", "Temperature measured", "timestamp", None, "{{ value_json.temp_at }}", None),
            ("sats", "GPS satellites", None, "satellites", "{{ value_json.sats }}", "measurement"),
            ("ttff", "GPS time to fix", "duration", "s", "{{ value_json.ttff_s }}", "measurement"),
            ("firmware", "Firmware", None, None, "{{ value_json.fw }}", None),
            ("energy_total", "Consumption since charging", None, "mAh", "{{ value_json.e_total }}", None),
            ("energy_gps", "Consumption GPS", None, "mAh", "{{ value_json.e_gps }}", None),
            ("battery_h", "Time on battery", "duration", "h", "{{ value_json.battery_h }}", None),
        ]
        for sid, name, dclass, unit, tpl, sclass in sensors:
            cfg = {"name": name, "unique_id": f"openpawtrack_{did}_{sid}", "state_topic": state_t,
                   "value_template": tpl, "device_class": dclass, "device": dev,
                   "entity_category": "diagnostic" if sid not in ("battery", "temperature", "last_seen") else None, **avail}
            if unit:
                cfg["unit_of_measurement"] = unit
            if sclass:
                cfg["state_class"] = sclass
            self._pub(f"{dp}/sensor/openpawtrack_{did}_{sid}/config", {k: v for k, v in cfg.items() if v is not None})
        self._pub(f"{dp}/binary_sensor/openpawtrack_{did}_charging/config", {
            "name": "Charging", "unique_id": f"openpawtrack_{did}_charging", "state_topic": state_t,
            "value_template": "{{ 'ON' if value_json.charging else 'OFF' }}", "device_class": "battery_charging",
            "device": dev, **avail})
        self._announced.add(key)

    def publish_device(self, d: DeviceState) -> None:
        self._announce_device(d)
        payload = asdict(d)
        payload["device_id"] = fmt_id(d.device_id)
        payload["last_seen"] = iso(d.last_seen_at)
        payload["temp_at"] = iso(d.temp_at)
        self._pub(f"{self.base}/device/{fmt_id(d.device_id)}/state", payload)
