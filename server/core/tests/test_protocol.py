# SPDX-License-Identifier: AGPL-3.0-only
import json
import pathlib
import sys

import pytest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from openpawtrack import protocol as p  # noqa: E402

VECTORS = json.loads((pathlib.Path(__file__).resolve().parents[3] / "docs" / "test-vectors.json").read_text())
KEY = bytes.fromhex(VECTORS["key_hex"])
DEV = VECTORS["device_id"]
S = p.State


def _sample_messages():
    return [
        p.Position(S.ACK_REQ | S.FIX_NEW, 3970, p.Fix(1796380800, 481371540, 115754490, 6), 9, 4, 65535),
        p.Position(S.HOME | S.TIME_VALID, 3970, p.Fix(1, 2, 3, 4), 0, 0, 7),
        p.Rest(S.ACK_REQ, 3950, 37, 500),
        p.Rest(S.ACK_REQ, 3950, 37, 500, -7.5),
        p.Position(S.FIX_NEW, 3970, p.Fix(1, 2, 3, 4), 8, 2, 9, 18.0),
        p.Heartbeat(S.CHARGING, 4150, p.ChargeState.FULL, 24.5, 1, 2),
        p.Heartbeat(S.CHARGING, 4150, p.ChargeState.FAULT, None, 1, 2),
        p.Backlog(S.BACKLOG_PENDING, 3900, [p.Fix(1, 2, 3, 4)] * 6),
        p.Status(S(0), 3880, -12.5, 1, 2, 3, 4, 5, 6, 7, 8),
        p.CmdAck(S(0), 3870, 99, p.CmdResult.REJECTED_BATTERY),
        p.Ack(1, 2, 3, [p.Command.search_start(), p.Command.reboot()]),
        p.Cmd([p.Command.set_param(p.Param.TX_POWER_DBM, 14), p.Command.get_status()]),
        p.Cmd([p.Command.led(30, p.LedPattern.STEADY), p.Command.set_param(p.Param.HOME_RSSI_DBM, (-55) & 0xFFFFFFFF)]),
    ]


@pytest.mark.parametrize("msg", _sample_messages(), ids=lambda m: type(m).__name__)
def test_roundtrip(msg):
    frame = p.encode(KEY, DEV, 1234, msg)
    assert len(frame) <= p.MAX_FRAME_LEN
    hdr, out = p.decode(KEY, frame)
    assert hdr.device_id == DEV and hdr.seq == 1234
    assert out == msg


@pytest.mark.parametrize("vec", VECTORS["vectors"], ids=lambda v: v["name"])
def test_vectors_decode_and_reencode(vec):
    frame = bytes.fromhex(vec["frame_hex"])
    hdr, msg = p.decode(KEY, frame)
    assert hdr.seq == vec["seq"]
    assert msg.TYPE.name == vec["type"]
    assert p.encode(KEY, DEV, vec["seq"], msg) == frame


def test_header_layout():
    frame = p.encode(KEY, DEV, 0x01020304, p.Rest(S(0), 3700, 1))
    assert frame[0] == 0b0010_0000            # version 1, uplink, profile 0
    assert frame[1:5] == DEV.to_bytes(4, "little")
    assert frame[5:9] == bytes([4, 3, 2, 1])
    dl = p.encode(KEY, DEV, 1, p.Cmd([p.Command.search_stop()]))
    assert dl[0] == 0b0011_0000               # version 1, downlink


def test_nonce_layout():
    n = p.nonce(0x11223344, 0x55667788, p.Direction.DOWNLINK)
    assert n == bytes.fromhex("44332211" "88776655" "01" "00000000")


@pytest.mark.parametrize("pos", [0, 4, 8, 9, 15, -1])
def test_any_bit_flip_is_rejected(pos):
    frame = bytearray(p.encode(KEY, DEV, 7, p.Rest(S(0), 3700, 1)))
    frame[pos] ^= 0x01
    with pytest.raises(p.ProtocolError):
        p.decode(KEY, bytes(frame))


def test_wrong_key_rejected():
    frame = p.encode(KEY, DEV, 7, p.Rest(S(0), 3700, 1))
    with pytest.raises(p.ProtocolError):
        p.decode(bytes(16), frame)


def test_direction_mismatch_rejected():
    # an uplink message type sealed with the downlink direction bit
    hdr = p.Header(DEV, 1, p.Direction.DOWNLINK)
    frame = p.seal(KEY, hdr, bytes([p.MsgType.REST]) + p.Rest(S(0), 3700, 1).pack_body())
    with pytest.raises(p.ProtocolError):
        p.decode(KEY, frame)


def test_unknown_version_rejected():
    frame = bytearray(p.encode(KEY, DEV, 7, p.Rest(S(0), 3700, 1)))
    frame[0] = (2 << 5)
    with pytest.raises(p.ProtocolError):
        p.decode(KEY, bytes(frame))


def test_replay_guard():
    g = p.ReplayGuard()
    g.accept(5)
    assert not g.check(5) and not g.check(4) and g.check(6)
    with pytest.raises(p.ProtocolError):
        g.accept(5)


def test_unknown_command_is_kept_raw():
    cmds = p.unpack_commands(bytes([0x7E, 2, 0xAA, 0xBB, 0x02, 0]))
    assert cmds[0].cmd == 0x7E and cmds[0].value == b"\xaa\xbb"
    assert cmds[1].cmd == p.CmdId.SEARCH_STOP


def test_batt_encoding():
    assert p.decode_batt_mv(p.encode_batt_mv(3970)) == 3970
    assert p.encode_batt_mv(1000) == 0 and p.encode_batt_mv(9000) == 255


def test_ping_slots():
    for dev in (0, 1, DEV, 0xFFFFFFFF):
        off = p.ping_slot_offset_ms(dev)
        assert 1000 <= off <= 58999
    now = 1796380800_000
    nxt = p.next_ping_slot_ms(DEV, now)
    assert now < nxt <= now + 60_000
    assert (nxt - p.ping_slot_offset_ms(DEV)) % 60_000 == 0
    assert VECTORS["ping_slot_offset_ms_period60"] == p.ping_slot_offset_ms(DEV)


def test_search_mode_fits_duty_cycle():
    # POSITION every 5 s (default) and every 3 s (minimum) must stay below 9 %
    t = p.airtime_ms(33)
    assert t / 5000 < 0.09
    assert t / (p.SEARCH_MIN_INTERVAL_S * 1000) < 0.09


def test_backlog_max_fits_frame():
    frame = p.encode(KEY, DEV, 1, p.Backlog(S(0), 3700, [p.Fix(1, 2, 3, 4)] * p.BACKLOG_MAX_ENTRIES))
    assert len(frame) <= p.MAX_FRAME_LEN


def test_temp_encoding():
    for t in (-40.0, -0.5, 0.0, 21.5, 85.0):
        assert p.decode_temp_c(p.encode_temp_c(t)) == t
    assert p.encode_temp_c(None) == p.TEMP_UNKNOWN and p.decode_temp_c(0xFF) is None
    assert p.encode_temp_c(-60) == 0 and p.encode_temp_c(200) == 254


def test_activity_delta_wraps():
    assert p.activity_delta_s(10, 22) == 60
    assert p.activity_delta_s(65530, 4) == 50


def test_search_interval_minimum():
    with pytest.raises(ValueError):
        p.Command.search_start(1800, 2)


def test_temperature_byte_is_optional():
    """Firmware 0.8 appends the temperature to POSITION and REST; older frames still decode."""
    old = p.encode(KEY, DEV, 9, p.Rest(S(0), 3700, 1))
    new = p.encode(KEY, DEV, 10, p.Rest(S(0), 3700, 1, 0, 21.5))
    assert len(new) == len(old) + 1
    assert p.decode(KEY, old)[1].temp_c is None
    assert p.decode(KEY, new)[1].temp_c == 21.5
    hdr = p.Header(DEV, 11, p.Direction.UPLINK)
    too_long = p.seal(KEY, hdr, bytes([p.MsgType.REST]) + p.Rest(S(0), 3700, 1).pack_body() + b"\x00\x00")
    with pytest.raises(p.ProtocolError):
        p.decode(KEY, too_long)
