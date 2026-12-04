# SPDX-License-Identifier: AGPL-3.0-only
"""Receivers: RAK3172 with stock RUI3 AT firmware (M1), and a simulator.

A receiver runs in its own thread and calls on_frame(RawFrame) for every frame.
"""

from __future__ import annotations

import logging
import math
import random
import re
import threading
import time
from typing import Callable

from . import protocol as p
from .core import RawFrame

log = logging.getLogger(__name__)

# RUI3 >= 4.x: "+EVT:RXP2P:-60:11:AABBCC"   (RSSI, SNR, payload hex)
_RX_ONE_LINE = re.compile(r"^\+EVT:RXP2P:(-?\d+):(-?\d+(?:\.\d+)?):([0-9A-Fa-f]+)\s*$")
# older RUI3: "+EVT:RXP2P, RSSI -60, SNR 11" followed by "+EVT:AABBCC"
_RX_LEGACY_HDR = re.compile(r"^\+EVT:RXP2P,\s*RSSI\s*(-?\d+),\s*SNR\s*(-?\d+)")
_RX_LEGACY_DATA = re.compile(r"^\+EVT:([0-9A-Fa-f]+)\s*$")


def parse_rui3_line(line: str, pending: dict) -> tuple[bytes, int, float] | None:
    """Parse one RUI3 output line. `pending` keeps state for the legacy two-line format."""
    line = line.strip()
    m = _RX_ONE_LINE.match(line)
    if m:
        return bytes.fromhex(m.group(3)), int(m.group(1)), float(m.group(2))
    m = _RX_LEGACY_HDR.match(line)
    if m:
        pending["rssi"], pending["snr"] = int(m.group(1)), float(m.group(2))
        return None
    m = _RX_LEGACY_DATA.match(line)
    if m and "rssi" in pending:
        rssi, snr = pending.pop("rssi"), pending.pop("snr")
        return bytes.fromhex(m.group(1)), rssi, snr
    return None


class Rui3Receiver(threading.Thread):
    def __init__(self, port: str, baud: int, init_cmds: list[str], receiver_id: str,
                 on_frame: Callable[[RawFrame], None]):
        super().__init__(daemon=True, name=f"rui3-{receiver_id}")
        self.port, self.baud, self.init_cmds = port, baud, init_cmds
        self.receiver_id, self.on_frame = receiver_id, on_frame
        self.stop_event = threading.Event()
        self.status = "starting"

    def _cmd(self, ser, cmd: str, timeout: float = 2.0) -> str:
        ser.reset_input_buffer()
        ser.write((cmd + "\r\n").encode())
        deadline, out = time.time() + timeout, []
        while time.time() < deadline:
            line = ser.readline().decode(errors="replace").strip()
            if not line:
                continue
            out.append(line)
            if line == "OK" or "ERROR" in line or line.startswith("AT_"):
                break
        reply = " | ".join(out) or "(no reply)"
        lvl = logging.INFO if reply.endswith("OK") else logging.WARNING
        log.log(lvl, "receiver %s: %s -> %s", self.receiver_id, cmd, reply)
        return reply

    def run(self) -> None:
        import serial  # pyserial
        backoff = 2
        while not self.stop_event.is_set():
            try:
                with serial.Serial(self.port, self.baud, timeout=1) as ser:
                    for cmd in self.init_cmds:
                        self._cmd(ser, cmd)
                        if cmd.startswith("AT+NWM"):
                            time.sleep(2)  # module may reboot when switching work mode
                    self.status = "receiving"
                    backoff = 2
                    pending: dict = {}
                    while not self.stop_event.is_set():
                        line = ser.readline().decode(errors="replace")
                        if not line.strip():
                            continue
                        res = parse_rui3_line(line, pending)
                        if res:
                            data, rssi, snr = res
                            self.on_frame(RawFrame(data, rssi, snr, self.receiver_id))
                        elif line.startswith("+EVT") or "ERROR" in line:
                            log.debug("receiver %s: %s", self.receiver_id, line.strip())
            except Exception as exc:  # serial errors, unplugged adapter
                self.status = f"error: {exc}"
                log.error("receiver %s: %s (retry in %d s)", self.receiver_id, exc, backoff)
                self.stop_event.wait(backoff)
                backoff = min(backoff * 2, 60)


class SimReceiver(threading.Thread):
    """Fake tracker + receiver for development and demos (serial_port = "sim").

    Registers a device "sim-tracker" for the animal "Simba" (if missing) and
    emits encrypted POSITION frames of a cat strolling around the home point.
    """

    SIM_DEVICE_ID = 0x51A0CA75

    def __init__(self, db, interval_s: int, home_lat: float, home_lon: float, receiver_id: str,
                 on_frame: Callable[[RawFrame], None]):
        super().__init__(daemon=True, name="sim")
        self.db, self.interval_s = db, interval_s
        self.home = (home_lat, home_lon)
        self.receiver_id, self.on_frame = receiver_id, on_frame
        self.stop_event = threading.Event()
        self.status = "simulating"

    def run(self) -> None:
        dev = self.db.device(self.SIM_DEVICE_ID)
        if dev is None:
            self.db.add_device(self.SIM_DEVICE_ID, "sim-tracker", "Simba")
            dev = self.db.device(self.SIM_DEVICE_ID)
        seq, activity, batt = max(dev.ul_seq + 1, 0), 0, 4150
        angle, rnd = 0.0, random.Random(42)
        while not self.stop_event.is_set():
            angle += rnd.uniform(0.2, 0.6)
            r = 40 + 60 * abs(math.sin(angle / 3))  # metres
            lat = self.home[0] + r * math.cos(angle) / 111_320
            lon = self.home[1] + r * math.sin(angle) / (111_320 * math.cos(math.radians(self.home[0])))
            activity = (activity + rnd.randint(0, 40)) & 0xFFFF
            batt = max(3500, batt - rnd.randint(0, 2))
            st = p.State.MOVING | p.State.FIX_NEW | p.State.TIME_VALID
            msg = p.Position(st, batt, p.Fix(int(time.time()), round(lat * 1e7), round(lon * 1e7),
                                            rnd.randint(3, 12)), sats=rnd.randint(6, 12),
                             ttff_s=rnd.randint(1, 8), activity=activity)
            frame = p.encode(dev.key, dev.device_id, seq, msg)
            seq += 1
            self.on_frame(RawFrame(frame, rnd.randint(-110, -70), rnd.uniform(-5, 9), self.receiver_id))
            self.stop_event.wait(self.interval_s)
