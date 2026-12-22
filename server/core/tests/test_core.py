# SPDX-License-Identifier: AGPL-3.0-only
import pathlib
import sqlite3
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from openpawtrack import battery, protocol as p  # noqa: E402
from openpawtrack.config import MqttConfig  # noqa: E402
from openpawtrack.core import Core, RawFrame, active_seconds, midnight  # noqa: E402
from openpawtrack.db import SCHEMA, Database  # noqa: E402
from openpawtrack.hotswap import DeviceView, select_active  # noqa: E402
from openpawtrack.mqtt import Publisher  # noqa: E402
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


def rest(key, seq, t, rest_min, activity=0, state=S(0)):
    return RawFrame(p.encode(key, 0xA1, seq, p.Rest(state, 3900, rest_min, activity)), -80, 5.0, "home", t)


def test_temperature_time_is_kept():
    db, core, key = setup()
    core.handle(pos(key, 1))
    msg = p.Rest(S(0), 3900, 5, 0, 3.5)
    d = core.handle(RawFrame(p.encode(key, 0xA1, 2, msg), -80, 5.0, "home", T0 + 600)).device
    assert d.temp_c == 3.5 and d.temp_at == T0 + 600
    # a frame without temperature keeps value and time
    d = core.handle(rest(key, 3, T0 + 1200, 15)).device
    assert d.temp_c == 3.5 and d.temp_at == T0 + 600


def test_still_since_and_mode():
    db, core, key = setup()
    animal = core.handle(pos(key, 1)).animal
    assert animal.mode == "active" and animal.still_since == T0 + 1
    # resting for 12 min; the rounded minutes of the next frame must not move the time
    a = core.handle(rest(key, 2, T0 + 1000, 12)).animal
    assert a.mode == "resting" and a.still_since == T0 + 1000 - 720
    assert core.handle(rest(key, 3, T0 + 1610, 22)).animal.still_since == T0 + 280
    # a STATUS frame says nothing about the cat
    st = p.Status(S(0), 3900, 20.0, 250, 45, 0, 0, 120, 24, 7, 3)
    res = core.handle(RawFrame(p.encode(key, 0xA1, 4, st), -80, 5.0, "home", T0 + 1620))
    assert res.animal.mode == "resting" and res.animal.still_since == T0 + 280
    d = res.device
    assert (d.e_gps, d.e_tx, d.e_base, d.e_total) == (2.5, 0.45, 1.2, 4.15)
    assert (d.battery_h, d.fix_ok, d.fix_fail) == (24, 7, 3)
    # plugged in
    hb = p.Heartbeat(S.CHARGING, 4150, p.ChargeState.CHARGING, 20.0, 0, 6)
    res = core.handle(RawFrame(p.encode(key, 0xA1, 5, hb), -80, 5.0, "home", T0 + 1700))
    assert res.animal.mode == "charging" and res.device.fw == "0.6"
    assert res.animal.still_since == T0 + 280


def test_gps_quality_comes_from_the_last_fix():
    db, core, key = setup()
    core.handle(pos(key, 1))
    d = core.handle(pos(key, 2, state=S.MOVING)).device
    assert d.sats == 9 and d.ttff_s == 4


def test_active_seconds():
    assert active_seconds([]) == 0 and active_seconds([(0, 5)]) == 0
    assert active_seconds([(0, 10), (600, 22), (1200, 22)]) == 60
    assert active_seconds([(0, 65530), (600, 4)]) == 50          # wrap
    assert active_seconds([(0, 500), (600, 3)]) == 15            # tracker rebooted


def test_active_today_starts_at_midnight():
    db, core, key = setup()
    noon = midnight(T0) + 12 * 3600
    day = midnight(noon)
    for seq, (t, act) in enumerate([(day - 7200, 0), (day - 300, 100), (day + 300, 110), (noon, 130)], 1):
        a = core.handle(rest(key, seq, t, 0, act)).animal
    assert a.active_today_s == 30 * 5


def test_old_database_gets_the_new_columns(tmp_path):
    path = str(tmp_path / "old.db")
    con = sqlite3.connect(path)
    con.executescript(SCHEMA)
    con.close()
    db = Database(path)
    core = Core(db)
    key = db.add_device(0xA1, "Minka A", "Minka")
    assert core.handle(pos(key, 1)).device.sats == 9
    db.conn.close()
    assert Core(Database(path)).device_state(0xA1).mode == "active"


def test_receiver_problem_is_published():
    pub, sent = Publisher(MqttConfig(), "test"), {}
    pub._pub = lambda topic, payload, retain=True: sent.__setitem__(topic, payload)
    for status, problem in (("starting", False), ("receiving", False), ("not responding", True),
                            ("error: gone", True), ("simulating", False)):
        pub.publish_receiver(status)
        assert sent["openpawtrack/receiver/home/state"] == {"status": status, "problem": problem}
    cfg = sent["homeassistant/binary_sensor/openpawtrack_receiver_home_problem/config"]
    assert cfg["device_class"] == "problem"


def test_mqtt_payloads():
    db, core, key = setup()
    res = core.handle(rest(key, 1, T0, 12))
    pub, sent = Publisher(MqttConfig(), "test"), {}
    pub._pub = lambda topic, payload, retain=True: sent.__setitem__(topic, payload)
    pub.publish_animal(res.animal)
    pub.publish_device(res.device)
    state = sent["openpawtrack/animal/minka/state"]
    assert state["mode"] == "resting" and state["active_today_min"] == 0
    assert state["last_motion"] == "2026-12-04T10:28:00+00:00"
    assert sent["homeassistant/sensor/openpawtrack_minka_mode/config"]["options"][:3] == ["active", "resting", "charging"]
    assert "device_class" not in sent["homeassistant/sensor/openpawtrack_000000a1_sats/config"]
    assert sent["openpawtrack/device/000000a1/state"]["e_total"] is None
