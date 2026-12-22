# SPDX-License-Identifier: AGPL-3.0-only
"""Receivers: RAK3172 with stock RUI3 AT firmware (M1), and a simulator.

A receiver runs in its own thread and calls on_frame(RawFrame) for every frame.
"""

from __future__ import annotations

import logging
import math
import queue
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
_TX_DONE = re.compile(r"^\+EVT:TXP2P")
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


CHECK_INTERVAL_S = 300       # ask the module "AT" this often
RETRY_INTERVAL_S = 30        # and this often after it did not answer
NOT_RESPONDING = "not responding"


class Rui3Receiver(threading.Thread):
    """status: starting | receiving | not responding | error: ...

    "not responding" means that commands get no answer. Frames may still arrive,
    e.g. when only the wire from the adapter's TX to the module's RX is loose.
    """

    def __init__(self, port: str, baud: int, init_cmds: list[str], receiver_id: str,
                 on_frame: Callable[[RawFrame], None], on_status: Callable[[str], None] | None = None):
        super().__init__(daemon=True, name=f"rui3-{receiver_id}")
        self.port, self.baud, self.init_cmds = port, baud, init_cmds
        self.receiver_id, self.on_frame, self.on_status = receiver_id, on_frame, on_status
        self.stop_event = threading.Event()
        self.status = "starting"
        self._pending: dict = {}
        self._tx: queue.Queue[tuple[bytes, int]] = queue.Queue()
        self._tx_done = False

    def send(self, data: bytes, preamble: int) -> None:
        """Transmit a downlink frame as soon as possible. Reception pauses meanwhile."""
        self._tx.put((data, preamble))

    def _set_status(self, status: str) -> None:
        if status == self.status:
            return
        self.status = status
        if self.on_status:
            self.on_status(status)

    def _line(self, line: str) -> bool:
        """Handle a line the module sends on its own. False if it is something else."""
        if _TX_DONE.match(line):
            self._tx_done = True
            return True
        res = parse_rui3_line(line, self._pending)
        if res:
            data, rssi, snr = res
            self.on_frame(RawFrame(data, rssi, snr, self.receiver_id))
            return True
        return line.startswith("+EVT")

    def _cmd(self, ser, cmd: str, timeout: float = 2.0) -> str | None:
        """Send a command and return the answer, None if there is none. Frames that arrive meanwhile count."""
        ser.write((cmd + "\r\n").encode())
        deadline, out = time.time() + timeout, []
        while time.time() < deadline:
            line = ser.readline().decode(errors="replace").strip()
            if not line or self._line(line):
                continue
            out.append(line)
            if line == "OK" or "ERROR" in line or line.startswith("AT_"):
                break
        return " | ".join(out) or None

    def _init_module(self, ser) -> bool:
        """Send the start-up commands. False if the module answered none of them."""
        answered = False
        for cmd in self.init_cmds:
            reply = self._cmd(ser, cmd)
            answered = answered or reply is not None
            log.log(logging.INFO if reply and reply.endswith("OK") else logging.WARNING,
                    "receiver %s: %s -> %s", self.receiver_id, cmd, reply or "(no reply)")
            if cmd.startswith("AT+NWM"):
                time.sleep(2)  # module may reboot when switching work mode
        return answered

    def _transmit(self, ser, data: bytes, preamble: int) -> None:
        """Send with the downlink settings (inverted IQ), then go back to receiving."""
        self._tx_done = False
        for cmd in ("AT+PRECV=0", f"AT+PPL={preamble}", "AT+IQINVER=1"):
            self._cmd(ser, cmd)
        reply = self._cmd(ser, f"AT+PSEND={data.hex().upper()}")
        deadline = time.time() + p.airtime_ms(len(data), preamble=preamble) / 1000 + 3
        ok = bool(reply) and "ERROR" not in reply
        while ok and not self._tx_done and time.time() < deadline:
            line = ser.readline().decode(errors="replace").strip()
            if line:
                self._line(line)
        for cmd in ("AT+PRECV=0", "AT+IQINVER=0", "AT+PPL=8", "AT+PRECV=65534"):
            self._cmd(ser, cmd)
        if not ok or not self._tx_done:
            log.warning("receiver %s: sending failed (%s)", self.receiver_id, reply or "no reply")

    def _check(self, ser) -> None:
        """Does the module still answer? One missed answer is repeated before it counts."""
        if self._cmd(ser, "AT") is not None or self._cmd(ser, "AT") is not None:
            if self.status == NOT_RESPONDING:
                log.info("receiver %s: answers again, setting it up", self.receiver_id)
                if not self._init_module(ser):
                    return
            self._set_status("receiving")
        elif self.status != NOT_RESPONDING:
            log.warning("receiver %s: does not answer; check the wire from the adapter's TX to RX2",
                        self.receiver_id)
            self._set_status(NOT_RESPONDING)

    def run(self) -> None:
        import serial  # pyserial
        backoff = 2
        while not self.stop_event.is_set():
            try:
                with serial.Serial(self.port, self.baud, timeout=0.2) as ser:
                    ser.reset_input_buffer()
                    self._pending.clear()
                    self._set_status("receiving" if self._init_module(ser) else NOT_RESPONDING)
                    backoff = 2
                    checked = time.monotonic()
                    while not self.stop_event.is_set():
                        line = ser.readline().decode(errors="replace").strip()
                        if line and not self._line(line) and "ERROR" in line:
                            log.debug("receiver %s: %s", self.receiver_id, line)
                        try:
                            self._transmit(ser, *self._tx.get_nowait())
                        except queue.Empty:
                            pass
                        wait = RETRY_INTERVAL_S if self.status == NOT_RESPONDING else CHECK_INTERVAL_S
                        if time.monotonic() - checked >= wait:
                            self._check(ser)
                            checked = time.monotonic()
            except Exception as exc:  # serial errors, unplugged adapter
                self._set_status(f"error: {exc}")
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
        self._commands: queue.Queue[bytes] = queue.Queue()
        self._search_until = 0.0

    def send(self, data: bytes, preamble: int) -> None:
        self._commands.put(data)

    def _answer(self, key: bytes, data: bytes, batt: int) -> p.CmdAck:
        """Do what the tracker firmware does with a command."""
        hdr, msg = p.decode(key, data)
        for c in msg.commands:
            if c.cmd == p.CmdId.SEARCH_START:
                self._search_until = time.time() + int.from_bytes(c.value[:2], "little")
            elif c.cmd == p.CmdId.SEARCH_STOP:
                self._search_until = 0.0
        search = p.State.SEARCH if self._search_until else p.State(0)
        return p.CmdAck(search | p.State.MOVING, batt, hdr.seq, p.CmdResult.OK)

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
            searching = time.time() < self._search_until
            if searching:
                st |= p.State.SEARCH
            msg = p.Position(st, batt, p.Fix(int(time.time()), round(lat * 1e7), round(lon * 1e7),
                                            rnd.randint(3, 12)), sats=rnd.randint(6, 12),
                             ttff_s=rnd.randint(1, 8), activity=activity,
                             temp_c=round(rnd.uniform(2, 20) * 2) / 2)
            frame = p.encode(dev.key, dev.device_id, seq, msg)
            seq += 1
            self.on_frame(RawFrame(frame, rnd.randint(-110, -70), rnd.uniform(-5, 9), self.receiver_id))
            try:
                data = self._commands.get(timeout=5 if searching else self.interval_s)
                frame = p.encode(dev.key, dev.device_id, seq, self._answer(dev.key, data, batt))
                seq += 1
                self.on_frame(RawFrame(frame, -80, 5.0, self.receiver_id))
            except queue.Empty:
                pass
