# SPDX-License-Identifier: AGPL-3.0-only
"""Reference codec for the OpenPawTrack radio protocol, version 1.

This module is the executable form of docs/protocol.md. Where the two
disagree, that is a bug: fix the document or the code, and regenerate the
test vectors (tools/gen_test_vectors.py).

All multi-byte integers are little-endian.
"""

from __future__ import annotations

import enum
import struct
from dataclasses import dataclass, field

from cryptography.hazmat.primitives.ciphers.aead import AESCCM

PROTOCOL_VERSION = 1
HEADER_LEN = 9
MIC_LEN = 4
MAX_FRAME_LEN = 120
KEY_LEN = 16

LAT_LON_UNKNOWN = 0x7FFFFFFF
BACKLOG_MAX_ENTRIES = 6


class Direction(enum.IntEnum):
    UPLINK = 0
    DOWNLINK = 1


class MsgType(enum.IntEnum):
    # uplink (tracker -> server)
    POSITION = 0x01
    REST = 0x02
    HEARTBEAT = 0x03
    BACKLOG = 0x04
    STATUS = 0x05
    CMD_ACK = 0x06
    # downlink (server -> tracker)
    ACK = 0x81
    CMD = 0x82


UPLINK_TYPES = {MsgType.POSITION, MsgType.REST, MsgType.HEARTBEAT,
                MsgType.BACKLOG, MsgType.STATUS, MsgType.CMD_ACK}
DOWNLINK_TYPES = {MsgType.ACK, MsgType.CMD}


class State(enum.IntFlag):
    ACK_REQ = 1 << 0
    CHARGING = 1 << 1
    MOVING = 1 << 2
    SEARCH = 1 << 3
    FIX_NEW = 1 << 4
    BACKLOG_PENDING = 1 << 5
    TIME_VALID = 1 << 6
    HOME = 1 << 7


class ChargeState(enum.IntEnum):
    NOT_CHARGING = 0
    CHARGING = 1
    FULL = 2
    FAULT = 3


class CmdId(enum.IntEnum):
    SEARCH_START = 0x01
    SEARCH_STOP = 0x02
    SET_PARAM = 0x03
    GET_STATUS = 0x04
    REBOOT = 0x05
    LED = 0x06


class Param(enum.IntEnum):
    NORMAL_INTERVAL_S = 0x01
    REST_THRESHOLD_S = 0x02
    PING_PERIOD_S = 0x03
    GPS_TIMEOUT_S = 0x04
    HEARTBEAT_INTERVAL_S = 0x05
    TX_POWER_DBM = 0x06
    SEARCH_MIN_BATT_MV = 0x07
    STATUS_INTERVAL_S = 0x08
    SEARCH_BLE = 0x09
    HOME_RSSI_DBM = 0x0A


class LedPattern(enum.IntEnum):
    OFF = 0
    BLINK_SLOW = 1   # 1 Hz
    BLINK_FAST = 2   # 4 Hz
    STEADY = 3


SEARCH_MIN_INTERVAL_S = 3


class CmdResult(enum.IntEnum):
    OK = 0
    UNKNOWN_CMD = 1
    REJECTED_BATTERY = 2
    INVALID_PARAM = 3


REBOOT_MAGIC = 0xB007


class ProtocolError(ValueError):
    """Frame is malformed, of an unknown version, or fails authentication."""


# --------------------------------------------------------------------------
# battery voltage encoding
# --------------------------------------------------------------------------

def encode_batt_mv(mv: int) -> int:
    """Encode a battery voltage in mV into one byte (2500..5050 mV, 10 mV steps)."""
    return max(0, min(255, (mv - 2500 + 5) // 10))


def decode_batt_mv(b: int) -> int:
    return 2500 + 10 * b


# --------------------------------------------------------------------------
# temperature encoding
# --------------------------------------------------------------------------

TEMP_UNKNOWN = 0xFF


def encode_temp_c(t: float | None) -> int:
    """Encode a temperature in deg C into one byte: (t + 40) * 2, -40..+87 C, 0.5 C steps.

    None encodes as 0xFF (unknown)."""
    if t is None:
        return TEMP_UNKNOWN
    return max(0, min(254, round((t + 40) * 2)))


def decode_temp_c(b: int) -> float | None:
    return None if b == TEMP_UNKNOWN else b / 2 - 40


def _opt_temp(t: float | None) -> bytes:
    """POSITION and REST end in an optional temperature byte; None leaves it out."""
    return b"" if t is None else bytes([encode_temp_c(t)])


def _tail_temp(body: bytes, n: int) -> float | None:
    return decode_temp_c(body[n]) if len(body) == n + 1 else None


# --------------------------------------------------------------------------
# header and crypto
# --------------------------------------------------------------------------

@dataclass(frozen=True)
class Header:
    device_id: int
    seq: int
    direction: Direction
    profile: int = 0
    version: int = PROTOCOL_VERSION

    def pack(self) -> bytes:
        if not 0 <= self.profile <= 3:
            raise ValueError("profile out of range")
        b0 = ((self.version & 0x7) << 5) | ((int(self.direction) & 1) << 4) | ((self.profile & 3) << 2)
        return struct.pack("<BII", b0, self.device_id, self.seq)

    @classmethod
    def unpack(cls, data: bytes) -> "Header":
        if len(data) < HEADER_LEN:
            raise ProtocolError("frame shorter than header")
        b0, device_id, seq = struct.unpack_from("<BII", data, 0)
        version = b0 >> 5
        if version != PROTOCOL_VERSION:
            raise ProtocolError(f"unsupported protocol version {version}")
        if b0 & 0x03:
            raise ProtocolError("reserved header bits set")
        return cls(device_id=device_id, seq=seq,
                   direction=Direction((b0 >> 4) & 1),
                   profile=(b0 >> 2) & 3, version=version)


def nonce(device_id: int, seq: int, direction: Direction) -> bytes:
    """13-byte CCM nonce: device_id(4) | seq(4) | direction(1) | 0x00 * 4."""
    return struct.pack("<IIB", device_id, seq, int(direction)) + b"\x00" * 4


def seal(key: bytes, header: Header, plaintext: bytes) -> bytes:
    """Build a complete frame: header || AES-128-CCM(plaintext) || MIC."""
    if len(key) != KEY_LEN:
        raise ValueError("key must be 16 bytes")
    hdr = header.pack()
    ct = AESCCM(key, tag_length=MIC_LEN).encrypt(
        nonce(header.device_id, header.seq, header.direction), plaintext, hdr)
    frame = hdr + ct
    if len(frame) > MAX_FRAME_LEN:
        raise ValueError(f"frame too long ({len(frame)} > {MAX_FRAME_LEN})")
    return frame


def open_frame(key: bytes, frame: bytes) -> tuple[Header, bytes]:
    """Authenticate and decrypt a frame. Returns (header, plaintext)."""
    if len(frame) > MAX_FRAME_LEN:
        raise ProtocolError("frame too long")
    header = Header.unpack(frame)
    if len(frame) < HEADER_LEN + 1 + MIC_LEN:
        raise ProtocolError("frame too short")
    try:
        pt = AESCCM(key, tag_length=MIC_LEN).decrypt(
            nonce(header.device_id, header.seq, header.direction),
            frame[HEADER_LEN:], frame[:HEADER_LEN])
    except Exception as exc:  # cryptography raises InvalidTag
        raise ProtocolError("authentication failed") from exc
    return header, pt


# --------------------------------------------------------------------------
# messages
# --------------------------------------------------------------------------

@dataclass
class Fix:
    time: int                    # Unix seconds, UTC
    lat_e7: int = LAT_LON_UNKNOWN
    lon_e7: int = LAT_LON_UNKNOWN
    hacc_m: int = 255

    def pack(self) -> bytes:
        return struct.pack("<IiiB", self.time, self.lat_e7, self.lon_e7, min(self.hacc_m, 255))

    @classmethod
    def unpack_from(cls, data: bytes, off: int) -> "Fix":
        t, lat, lon, hacc = struct.unpack_from("<IiiB", data, off)
        return cls(t, lat, lon, hacc)

    SIZE = 13


@dataclass
class Position:
    state: State
    batt_mv: int
    fix: Fix
    sats: int = 0
    ttff_s: int = 0
    activity: int = 0            # cumulative active time, 5 s units, wraps at 2^16
    temp_c: float | None = None  # optional trailing byte (firmware 0.8+)
    TYPE = MsgType.POSITION

    def pack_body(self) -> bytes:
        return (struct.pack("<BBH", int(self.state), encode_batt_mv(self.batt_mv), self.activity & 0xFFFF)
                + self.fix.pack() + struct.pack("<BB", min(self.sats, 255), min(self.ttff_s, 255))
                + _opt_temp(self.temp_c))


@dataclass
class Rest:
    state: State
    batt_mv: int
    rest_min: int
    activity: int = 0            # cumulative active time, 5 s units, wraps at 2^16
    temp_c: float | None = None  # optional trailing byte (firmware 0.8+)
    TYPE = MsgType.REST

    def pack_body(self) -> bytes:
        return struct.pack("<BBHH", int(self.state), encode_batt_mv(self.batt_mv),
                           self.activity & 0xFFFF, min(self.rest_min, 0xFFFF)) + _opt_temp(self.temp_c)


@dataclass
class Heartbeat:
    state: State
    batt_mv: int
    charge: ChargeState
    temp_c: float | None
    fw_major: int
    fw_minor: int
    TYPE = MsgType.HEARTBEAT

    def pack_body(self) -> bytes:
        return struct.pack("<BBBBBB", int(self.state), encode_batt_mv(self.batt_mv),
                           int(self.charge), encode_temp_c(self.temp_c), self.fw_major, self.fw_minor)


@dataclass
class Backlog:
    state: State
    batt_mv: int
    fixes: list[Fix]
    TYPE = MsgType.BACKLOG

    def pack_body(self) -> bytes:
        if not 1 <= len(self.fixes) <= BACKLOG_MAX_ENTRIES:
            raise ValueError("backlog must carry 1..6 fixes")
        return (struct.pack("<BBB", int(self.state), encode_batt_mv(self.batt_mv), len(self.fixes))
                + b"".join(f.pack() for f in self.fixes))


@dataclass
class Status:
    """Energy accounting since the last full charge, in units of 0.01 mAh."""
    state: State
    batt_mv: int
    temp_c: float | None
    e_gps: int
    e_tx: int
    e_rx: int
    e_ble: int
    e_base: int
    uptime_h: int
    fix_ok: int
    fix_fail: int
    TYPE = MsgType.STATUS

    def pack_body(self) -> bytes:
        vals = [self.e_gps, self.e_tx, self.e_rx, self.e_ble, self.e_base,
                self.uptime_h, self.fix_ok, self.fix_fail]
        return struct.pack("<BBB8H", int(self.state), encode_batt_mv(self.batt_mv),
                           encode_temp_c(self.temp_c), *[min(v, 0xFFFF) for v in vals])


@dataclass
class CmdAck:
    state: State
    batt_mv: int
    cmd_seq: int
    result: CmdResult
    TYPE = MsgType.CMD_ACK

    def pack_body(self) -> bytes:
        return struct.pack("<BBIB", int(self.state), encode_batt_mv(self.batt_mv), self.cmd_seq, int(self.result))


# ---- commands (TLV) ------------------------------------------------------

@dataclass
class Command:
    cmd: CmdId
    value: bytes = b""

    def pack(self) -> bytes:
        if len(self.value) > 255:
            raise ValueError("command value too long")
        return struct.pack("<BB", int(self.cmd), len(self.value)) + self.value

    @staticmethod
    def search_start(duration_s: int = 1800, interval_s: int = 5) -> "Command":
        if interval_s < SEARCH_MIN_INTERVAL_S:
            raise ValueError("search interval must be >= 3 s")
        return Command(CmdId.SEARCH_START, struct.pack("<HB", duration_s, interval_s))

    @staticmethod
    def search_stop() -> "Command":
        return Command(CmdId.SEARCH_STOP)

    @staticmethod
    def set_param(param: Param, value: int) -> "Command":
        return Command(CmdId.SET_PARAM, struct.pack("<BI", int(param), value))

    @staticmethod
    def get_status() -> "Command":
        return Command(CmdId.GET_STATUS)

    @staticmethod
    def reboot() -> "Command":
        return Command(CmdId.REBOOT, struct.pack("<H", REBOOT_MAGIC))

    @staticmethod
    def led(duration_s: int = 60, pattern: "LedPattern" = LedPattern.BLINK_SLOW) -> "Command":
        return Command(CmdId.LED, struct.pack("<HB", duration_s, int(pattern)))


def pack_commands(cmds: list[Command]) -> bytes:
    return b"".join(c.pack() for c in cmds)


def unpack_commands(data: bytes) -> list[Command]:
    out, off = [], 0
    while off < len(data):
        if off + 2 > len(data):
            raise ProtocolError("truncated command TLV")
        cid, ln = data[off], data[off + 1]
        off += 2
        if off + ln > len(data):
            raise ProtocolError("truncated command value")
        try:
            cmd = CmdId(cid)
        except ValueError:
            cmd = cid  # unknown: keep raw id, receiver answers UNKNOWN_CMD
        out.append(Command(cmd, data[off:off + ln]))
        off += ln
    return out


@dataclass
class Ack:
    ack_seq: int
    time_s: int
    time_ms: int
    commands: list[Command] = field(default_factory=list)
    TYPE = MsgType.ACK

    def pack_body(self) -> bytes:
        return struct.pack("<IIH", self.ack_seq, self.time_s, self.time_ms) + pack_commands(self.commands)


@dataclass
class Cmd:
    commands: list[Command]
    TYPE = MsgType.CMD

    def pack_body(self) -> bytes:
        if not self.commands:
            raise ValueError("CMD frame needs at least one command")
        return pack_commands(self.commands)


Message = Position | Rest | Heartbeat | Backlog | Status | CmdAck | Ack | Cmd


def encode(key: bytes, device_id: int, seq: int, msg: Message, profile: int = 0) -> bytes:
    direction = Direction.DOWNLINK if msg.TYPE in DOWNLINK_TYPES else Direction.UPLINK
    hdr = Header(device_id=device_id, seq=seq, direction=direction, profile=profile)
    return seal(key, hdr, bytes([int(msg.TYPE)]) + msg.pack_body())


def _need(body: bytes, n: int, name: str, optional: int = 0) -> None:
    if not n <= len(body) <= n + optional:
        raise ProtocolError(f"{name}: body length {len(body)}, expected {n}")


def decode(key: bytes, frame: bytes) -> tuple[Header, Message]:
    header, pt = open_frame(key, frame)
    try:
        mtype = MsgType(pt[0])
    except ValueError as exc:
        raise ProtocolError(f"unknown message type 0x{pt[0]:02x}") from exc
    want_dir = Direction.DOWNLINK if mtype in DOWNLINK_TYPES else Direction.UPLINK
    if header.direction != want_dir:
        raise ProtocolError("message type does not match direction")
    b = pt[1:]

    if mtype == MsgType.POSITION:
        _need(b, 19, "POSITION", optional=1)
        st, bt, act = struct.unpack_from("<BBH", b, 0)
        return header, Position(State(st), decode_batt_mv(bt), Fix.unpack_from(b, 4), b[17], b[18], act,
                                _tail_temp(b, 19))
    if mtype == MsgType.REST:
        _need(b, 6, "REST", optional=1)
        st, bt, act, rm = struct.unpack_from("<BBHH", b, 0)
        return header, Rest(State(st), decode_batt_mv(bt), rm, act, _tail_temp(b, 6))
    if mtype == MsgType.HEARTBEAT:
        _need(b, 6, "HEARTBEAT")
        st, bt, ch, tc, ma, mi = struct.unpack("<BBBBBB", b)
        return header, Heartbeat(State(st), decode_batt_mv(bt), ChargeState(ch), decode_temp_c(tc), ma, mi)
    if mtype == MsgType.BACKLOG:
        if len(b) < 3:
            raise ProtocolError("BACKLOG too short")
        n = b[2]
        if not 1 <= n <= BACKLOG_MAX_ENTRIES:
            raise ProtocolError("BACKLOG entry count out of range")
        _need(b, 3 + n * Fix.SIZE, "BACKLOG")
        fixes = [Fix.unpack_from(b, 3 + i * Fix.SIZE) for i in range(n)]
        return header, Backlog(State(b[0]), decode_batt_mv(b[1]), fixes)
    if mtype == MsgType.STATUS:
        _need(b, 19, "STATUS")
        st, bt, tc, *vals = struct.unpack("<BBB8H", b)
        return header, Status(State(st), decode_batt_mv(bt), decode_temp_c(tc), *vals)
    if mtype == MsgType.CMD_ACK:
        _need(b, 7, "CMD_ACK")
        st, bt, cs, res = struct.unpack("<BBIB", b)
        return header, CmdAck(State(st), decode_batt_mv(bt), cs, CmdResult(res))
    if mtype == MsgType.ACK:
        if len(b) < 10:
            raise ProtocolError("ACK too short")
        a, ts, tms = struct.unpack_from("<IIH", b, 0)
        return header, Ack(a, ts, tms, unpack_commands(b[10:]))
    if mtype == MsgType.CMD:
        cmds = unpack_commands(b)
        if not cmds:
            raise ProtocolError("CMD without commands")
        return header, Cmd(cmds)
    raise ProtocolError("unhandled message type")  # pragma: no cover


# --------------------------------------------------------------------------
# replay protection and ping slots
# --------------------------------------------------------------------------

class ReplayGuard:
    """Accepts a frame only if its seq is strictly greater than the last one."""

    def __init__(self, last_seq: int = -1):
        self.last_seq = last_seq

    def check(self, seq: int) -> bool:
        return seq > self.last_seq

    def accept(self, seq: int) -> None:
        if not self.check(seq):
            raise ProtocolError(f"replayed or stale seq {seq} (last {self.last_seq})")
        self.last_seq = seq


def ping_slot_offset_ms(device_id: int, period_s: int = 60) -> int:
    """Offset of a device's ping slot within each period, in ms (1000 .. period-1001)."""
    h = (device_id * 2654435761) & 0xFFFFFFFF
    return 1000 + h % (period_s * 1000 - 2000)


def next_ping_slot_ms(device_id: int, now_ms: int, period_s: int = 60) -> int:
    """Unix time in ms of the next ping slot strictly after now_ms."""
    p = period_s * 1000
    start = (now_ms // p) * p + ping_slot_offset_ms(device_id, period_s)
    return start if start > now_ms else start + p


# --------------------------------------------------------------------------
# airtime
# --------------------------------------------------------------------------

def airtime_ms(payload_len: int, sf: int = 9, bw_hz: int = 125_000, cr: int = 1,
               preamble: int = 8, crc: bool = True, implicit_header: bool = False) -> float:
    """LoRa time on air (Semtech AN1200.13)."""
    import math
    de = 1 if (bw_hz == 125_000 and sf >= 11) else 0
    tsym = (2 ** sf) / bw_hz
    n = 8 + max(math.ceil((8 * payload_len - 4 * sf + 28 + 16 * int(crc) - 20 * int(implicit_header))
                          / (4 * (sf - 2 * de))) * (cr + 4), 0)
    return ((preamble + 4.25) + n) * tsym * 1000


def activity_delta_s(prev: int, cur: int) -> int:
    """Active seconds between two activity counter readings (handles one wrap)."""
    return ((cur - prev) & 0xFFFF) * 5
