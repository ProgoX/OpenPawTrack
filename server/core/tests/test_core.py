# SPDX-License-Identifier: AGPL-3.0-only
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from openpawtrack import battery, protocol as p  # noqa: E402
from openpawtrack.core import Core, RawFrame  # noqa: E402
from openpawtrack.db import Database  # noqa: E402
from openpawtrack.hotswap import DeviceView, select_active  # noqa: E402
from openpawtrack.receiver import parse_rui3_line  # noqa: E402

S = p.State
T0 = 1_796_380_800


def setup():
    db = Database(":memory:")
    key = db.add_device(0xA1, "Minka A", "Minka")
    return db, Core(db), key


def pos(key, seq, state=S.MOVING | S.FIX_NEW | S.TIME_VALID, t=T0, lat=481371540, dev=0xA1):
    msg = p.Position(state, 3970, p.Fix(t, lat, 115754490, 6), 9, 4, activity=seq)
    return RawFrame(p.encode(key, dev, seq, msg), -90, 5.0, "home", T0 + seq)


def test_position_is_stored_and_attributed():
    db, core, key = setup()
    res = core.handle(pos(key, 1))
    assert res.ok and res.animal.lat == 48.137154 and res.animal.active_device == 0xA1
    assert res.device.batt_mv == 3970 and res.device.rssi == -90
    assert core.track(res.animal.animal_id, 0)[0]["source"] == "live"


def test_unknown_device_ignored():
    db, core, key = setup()
    assert core.handle(pos(key, 1, dev=0xB2)).reason == "unknown device"


def test_wrong_key_rejected():
    db, core, key = setup()
    assert core.handle(pos(bytes(16), 1)).reason.startswith("decode")


def test_replay_rejected():
    db, core, key = setup()
    f = pos(key, 5)
    assert core.handle(f).ok
    assert core.handle(f).reason == "replay"
    assert core.handle(pos(key, 4)).reason == "replay"
    assert core.handle(pos(key, 6, t=T0 + 1)).ok


def test_no_fix_does_not_store_position():
    db, core, key = setup()
    core.handle(pos(key, 1, state=S.MOVING | S.TIME_VALID))
    assert db.query("SELECT COUNT(*) AS n FROM fix")[0]["n"] == 0


def test_rekey_resets_counter():
    db, core, key = setup()
    core.handle(pos(key, 100))
    key2 = db.add_device(0xA1, "Minka A", "Minka")
    assert core.handle(pos(key2, 0, t=T0 + 5)).ok


def test_hotswap_rule():
    now = 10_000
    a = DeviceView(1, False, now - 60, now - 60, None)
    b = DeviceView(2, True, now - 30, now - 30, None)          # charging
    assert select_active([a, b], now).active == 1
    c = DeviceView(3, False, now - 10, now - 10, None)          # moved more recently
    sel = select_active([a, c], now)
    assert sel.active == 3 and sel.conflict
    d = DeviceView(4, False, now - 5000, now - 5000, None)      # stale
    assert select_active([d], now).active is None
    e = DeviceView(5, False, now - 10, now - 10, now - 100)     # tie on motion -> later unplug wins
    f = DeviceView(6, False, now - 10, now - 10, now - 50)
    assert select_active([e, f], now).active == 6


def test_unplug_is_recorded():
    db, core, key = setup()
    core.handle(RawFrame(p.encode(key, 0xA1, 1, p.Heartbeat(S.CHARGING, 4150, p.ChargeState.CHARGING, 20, 0, 1)),
                         -60, 9, "home", T0))
    assert core.device_state(0xA1).charging
    core.handle(pos(key, 2))
    row = db.query("SELECT last_unplugged_at FROM device_status WHERE device_id = ?", (0xA1,))[0]
    assert row["last_unplugged_at"] == T0 + 2


def test_battery_percent():
    assert battery.percent(4200) == 100 and battery.percent(3000) == 0
    assert 45 <= battery.percent(3830) <= 50 and battery.percent(None) is None


def test_rui3_parser():
    pend = {}
    assert parse_rui3_line("+EVT:RXP2P:-60:11:AABB\r\n", pend) == (b"\xaa\xbb", -60, 11.0)
    assert parse_rui3_line("+EVT:RXP2P, RSSI -71, SNR 7", pend) is None
    assert parse_rui3_line("+EVT:CCDD", pend) == (b"\xcc\xdd", -71, 7.0)
    assert parse_rui3_line("OK", pend) is None
    assert parse_rui3_line("+EVT:RXP2P RECEIVE TIMEOUT", pend) is None
