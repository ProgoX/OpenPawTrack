# SPDX-License-Identifier: AGPL-3.0-only
"""Frame processing: raw radio frame -> decrypted message -> stored state -> events."""

from __future__ import annotations

import logging
import time
from dataclasses import dataclass, field

from . import battery, protocol as p
from .db import Database
from .hotswap import DeviceView, select_active

log = logging.getLogger(__name__)


@dataclass
class RawFrame:
    data: bytes
    rssi: int | None = None
    snr: float | None = None
    receiver_id: str = "home"
    t_utc: float = field(default_factory=time.time)


@dataclass
class AnimalState:
    animal_id: int
    name: str
    active_device: int | None
    conflict: bool
    lat: float | None
    lon: float | None
    hacc_m: int | None
    fix_time: int | None
    stale: bool
    home: bool
    mode: str | None = None           # active | resting | charging
    still_since: int | None = None    # last motion
    active_today_s: int = 0
    search: str = "idle"              # idle | starting | active | stopping | failed | rejected
    locate: str = "idle"              # idle | locating | updated | no_fix | failed | rejected


@dataclass
class DeviceState:
    device_id: int
    name: str
    animal: str | None
    batt_mv: int | None
    batt_pct: int | None
    temp_c: float | None
    charging: bool
    moving: bool
    search: bool
    home: bool
    last_seen_at: int | None
    rssi: int | None
    snr: float | None
    mode: str | None = None
    still_since: int | None = None
    sats: int | None = None
    ttff_s: int | None = None
    fw: str | None = None
    e_gps: float | None = None
    e_tx: float | None = None
    e_base: float | None = None
    e_total: float | None = None
    battery_h: int | None = None
    fix_ok: int | None = None
    fix_fail: int | None = None
    temp_at: int | None = None       # when temp_c was measured


@dataclass
class Result:
    ok: bool
    reason: str = ""
    device: DeviceState | None = None
    animal: AnimalState | None = None
    message: object = None


def fmt_id(device_id: int) -> str:
    return f"{device_id:08x}"


def active_seconds(readings: list[tuple[int, int]]) -> int:
    """Active time from (received_at, counter) readings in time order (protocol.md §5.6).

    More activity than time passed means that the tracker restarted its counter.
    """
    total = 0
    for (t0, c0), (t1, c1) in zip(readings, readings[1:]):
        limit = t1 - t0 + 10
        delta = p.activity_delta_s(c0, c1)
        if delta > limit:
            delta = min(c1 * 5, limit)
        total += delta
    return total


def midnight(now: int) -> int:
    t = time.localtime(now)
    return int(time.mktime((t.tm_year, t.tm_mon, t.tm_mday, 0, 0, 0, 0, 0, -1)))


class Core:
    def __init__(self, db: Database, stale_after_s: int = 1800):
        self.db = db
        self.stale_after_s = stale_after_s
        self._unknown_logged: set[int] = set()
        self.downlink = None              # set by the app; without it there is no search mode

    # ------------------------------------------------------------------
    def handle(self, raw: RawFrame) -> Result:
        try:
            hdr = p.Header.unpack(raw.data)
        except p.ProtocolError as exc:
            log.debug("drop frame: %s", exc)
            return Result(False, f"header: {exc}")
        if hdr.direction != p.Direction.UPLINK:
            return Result(False, "not an uplink")

        dev = self.db.device(hdr.device_id)
        if dev is None:
            if hdr.device_id not in self._unknown_logged:
                log.info("frame from unknown device %s (not registered, ignored)", fmt_id(hdr.device_id))
                self._unknown_logged.add(hdr.device_id)
            return Result(False, "unknown device")

        try:
            _, msg = p.decode(dev.key, raw.data)
        except p.ProtocolError as exc:
            log.warning("device %s: %s", fmt_id(dev.device_id), exc)
            return Result(False, f"decode: {exc}")

        if hdr.seq <= dev.ul_seq:
            log.warning("device %s: replayed/stale seq %d (last %d)", fmt_id(dev.device_id), hdr.seq, dev.ul_seq)
            return Result(False, "replay")

        now = int(raw.t_utc)
        self.db.set_ul_seq(dev.device_id, hdr.seq)
        self._store(dev.device_id, dev.animal_id, hdr, msg, raw, now)
        dstate = self.device_state(dev.device_id)
        astate = self.animal_state(dev.animal_id, now) if dev.animal_id else None
        log.info("device %s seq %d %s batt %s mV rssi %s", fmt_id(dev.device_id), hdr.seq,
                 msg.TYPE.name, getattr(msg, "batt_mv", "?"), raw.rssi)
        return Result(True, device=dstate, animal=astate, message=msg)

    # ------------------------------------------------------------------
    def _store(self, device_id: int, animal_id: int | None, hdr: p.Header, msg, raw: RawFrame, now: int) -> None:
        state = p.State(getattr(msg, "state", 0))
        batt = getattr(msg, "batt_mv", None)
        db = self.db
        db.execute(
            "INSERT INTO uplink(device_id, seq, type, state, batt_mv, rssi, snr, receiver_id, received_at)"
            " VALUES (?,?,?,?,?,?,?,?,?)",
            (device_id, hdr.seq, msg.TYPE.name, int(state), batt, raw.rssi, raw.snr, raw.receiver_id, now))

        prev = db.query("SELECT charging FROM device_status WHERE device_id = ?", (device_id,))
        was_charging = bool(prev[0]["charging"]) if prev else False
        charging = bool(state & p.State.CHARGING)
        moving = bool(state & p.State.MOVING) or (isinstance(msg, p.Position) and bool(state & p.State.FIX_NEW))

        sets = ["batt_mv = COALESCE(?, batt_mv)", "charging = ?", "moving = ?", "search = ?", "home = ?",
                "last_seen_at = ?", "last_rssi = ?", "last_snr = ?", "last_type = ?"]
        args: list = [batt, int(charging), int(moving), int(bool(state & p.State.SEARCH)),
                      int(bool(state & p.State.HOME)), now, raw.rssi, raw.snr, msg.TYPE.name]
        if moving:
            sets.append("last_motion_at = ?")
            args.append(now)
        if was_charging and not charging:
            sets.append("last_unplugged_at = ?")
            args.append(now)
        mode = ("searching" if state & p.State.SEARCH else "charging" if charging else "resting" if isinstance(msg, p.Rest)
                else "active" if isinstance(msg, p.Position) else None)
        if mode:  # the other messages do not say what the cat is doing
            sets.append("mode = ?")
            args.append(mode)
        still = self._still_since(device_id, msg, state, now)
        if still is not None:
            sets.append("still_since = ?")
            args.append(still)
        extra = {}
        if isinstance(msg, p.Position) and state & p.State.FIX_NEW:
            extra = {"sats": msg.sats, "ttff_s": msg.ttff_s}
        elif isinstance(msg, p.Heartbeat):
            extra = {"fw": f"{msg.fw_major}.{msg.fw_minor}"}
        elif isinstance(msg, p.Status):
            extra = {"e_gps": msg.e_gps / 100, "e_tx": msg.e_tx / 100, "e_base": msg.e_base / 100,
                     "battery_h": msg.uptime_h, "fix_ok": msg.fix_ok, "fix_fail": msg.fix_fail}
        for col, val in extra.items():
            sets.append(f"{col} = ?")
            args.append(val)
        temp = getattr(msg, "temp_c", None)
        if temp is not None:
            sets.append("temp_c = ?, temp_at = ?")
            args += [temp, now]
        db.execute(f"UPDATE device_status SET {', '.join(sets)} WHERE device_id = ?", (*args, device_id))

        if isinstance(msg, (p.Position, p.Rest)):
            db.execute("INSERT OR IGNORE INTO activity(device_id, received_at, counter) VALUES (?,?,?)",
                       (device_id, now, msg.activity))

        fixes: list[tuple[p.Fix, str]] = []
        if isinstance(msg, p.Position) and state & p.State.FIX_NEW:
            fixes.append((msg.fix, "search" if state & p.State.SEARCH else "live"))
        elif isinstance(msg, p.Backlog):
            fixes.extend((f, "backlog") for f in msg.fixes)
        for fx, source in fixes:
            if fx.lat_e7 == p.LAT_LON_UNKNOWN:
                continue
            attributed = animal_id if self._active_at(animal_id, device_id, now) else None
            db.execute(
                "INSERT OR IGNORE INTO fix(device_id, fix_time, lat_e7, lon_e7, hacc_m, source,"
                " attributed_animal_id, received_at) VALUES (?,?,?,?,?,?,?,?)",
                (device_id, fx.time, fx.lat_e7, fx.lon_e7, fx.hacc_m, source, attributed, now))

    def _still_since(self, device_id: int, msg, state: p.State, now: int) -> int | None:
        """When did the tracker last move? None = no news. Call before the activity is stored."""
        row = self.db.query("SELECT still_since FROM device_status WHERE device_id = ?", (device_id,))
        old = row[0]["still_since"] if row else None
        if isinstance(msg, p.Rest):
            new = now - msg.rest_min * 60
            # rest_min is rounded: do not let the time jitter from frame to frame
            return old if old is not None and abs(new - old) < 120 else new
        if isinstance(msg, p.Position):
            last = self.db.query("SELECT counter FROM activity WHERE device_id = ?"
                                 " ORDER BY received_at DESC LIMIT 1", (device_id,))
            if old is None or not last or last[0]["counter"] != msg.activity:
                return now
            return None
        return now if old is None and state & p.State.MOVING else None

    def _active_at(self, animal_id: int | None, device_id: int, now: int) -> bool:
        # M1/M2: attribute by the current selection. M5 replaces this with activity intervals.
        if animal_id is None:
            return False
        sel = select_active(self._views(animal_id), now, self.stale_after_s)
        return sel.active == device_id or sel.active is None

    # ------------------------------------------------------------------
    def _views(self, animal_id: int) -> list[DeviceView]:
        rows = self.db.query(
            """SELECT d.device_id, s.charging, s.last_seen_at, s.last_motion_at, s.last_unplugged_at
               FROM device d JOIN device_status s ON s.device_id = d.device_id
               WHERE d.animal_id = ?""", (animal_id,))
        return [DeviceView(r["device_id"], bool(r["charging"]), r["last_seen_at"],
                           r["last_motion_at"], r["last_unplugged_at"]) for r in rows]

    def device_state(self, device_id: int) -> DeviceState | None:
        rows = self.db.query(
            """SELECT d.device_id, d.name, a.name AS animal, s.* FROM device d
               LEFT JOIN animal a ON a.id = d.animal_id
               LEFT JOIN device_status s ON s.device_id = d.device_id
               WHERE d.device_id = ?""", (device_id,))
        if not rows:
            return None
        r = rows[0]
        return DeviceState(device_id, r["name"], r["animal"], r["batt_mv"], battery.percent(r["batt_mv"]),
                           r["temp_c"], bool(r["charging"]), bool(r["moving"]), bool(r["search"]),
                           bool(r["home"]), r["last_seen_at"], r["last_rssi"], r["last_snr"],
                           r["mode"], r["still_since"], r["sats"], r["ttff_s"], r["fw"],
                           r["e_gps"], r["e_tx"], r["e_base"],
                           None if r["e_gps"] is None else round(r["e_gps"] + r["e_tx"] + r["e_base"], 2),
                           r["battery_h"], r["fix_ok"], r["fix_fail"], r["temp_at"])

    def tracker_of(self, animal_id: int) -> int | None:
        """The tracker to send commands to: the active one, else the one heard last."""
        sel = select_active(self._views(animal_id), int(time.time()), self.stale_after_s)
        if sel.active is not None:
            return sel.active
        rows = self.db.query("SELECT d.device_id FROM device d JOIN device_status s ON s.device_id = d.device_id"
                             " WHERE d.animal_id = ? ORDER BY s.last_seen_at DESC LIMIT 1", (animal_id,))
        return rows[0]["device_id"] if rows else None

    def set_search(self, animal_id: int, on: bool) -> bool:
        device_id = self.tracker_of(animal_id)
        return bool(self.downlink and device_id is not None and self.downlink.search(device_id, on))

    def locate(self, animal_id: int) -> bool:
        """Fetch one fresh position, also while the tracker rests."""
        device_id = self.tracker_of(animal_id)
        return bool(self.downlink and device_id is not None and self.downlink.locate(device_id))

    def active_today_s(self, animal_id: int, now: int) -> int:
        start, total = midnight(now), 0
        for d in self.db.query("SELECT device_id FROM device WHERE animal_id = ?", (animal_id,)):
            rows = self.db.query(
                "SELECT received_at, counter FROM activity WHERE device_id = ? AND received_at >= COALESCE("
                " (SELECT MAX(received_at) FROM activity WHERE device_id = ? AND received_at < ?), 0)"
                " ORDER BY received_at", (d["device_id"], d["device_id"], start))
            total += active_seconds([(r["received_at"], r["counter"]) for r in rows])
        return min(total, now - start)

    def animal_state(self, animal_id: int, now: int | None = None) -> AnimalState | None:
        now = int(now or time.time())
        rows = self.db.query("SELECT * FROM animal WHERE id = ?", (animal_id,))
        if not rows:
            return None
        a = rows[0]
        sel = select_active(self._views(animal_id), now, self.stale_after_s)
        fix = self.db.query(
            "SELECT * FROM fix WHERE attributed_animal_id = ? ORDER BY fix_time DESC LIMIT 1", (animal_id,))
        home = False
        if sel.active is not None:
            st = self.db.query("SELECT home FROM device_status WHERE device_id = ?", (sel.active,))
            home = bool(st and st[0]["home"])
        # what it is doing: from the active tracker, else from the one heard last
        dev = self.db.query(
            "SELECT d.device_id, s.search, s.mode, s.still_since FROM device d JOIN device_status s ON s.device_id = d.device_id"
            " WHERE d.animal_id = ? ORDER BY d.device_id = ? DESC, s.last_seen_at DESC LIMIT 1",
            (animal_id, sel.active if sel.active is not None else -1))
        doing = (dev[0]["mode"] if dev else None, dev[0]["still_since"] if dev else None,
                 self.active_today_s(animal_id, now),
                 self.downlink.status(dev[0]["device_id"], bool(dev[0]["search"]))
                 if self.downlink and dev else "idle",
                 self.downlink.locate_status(dev[0]["device_id"]) if self.downlink and dev else "idle")
        if fix:
            f = fix[0]
            return AnimalState(animal_id, a["name"], sel.active, sel.conflict, f["lat_e7"] / 1e7,
                               f["lon_e7"] / 1e7, f["hacc_m"], f["fix_time"], sel.active is None, home,
                               *doing)
        return AnimalState(animal_id, a["name"], sel.active, sel.conflict, None, None, None, None, True, home,
                           *doing)

    def all_states(self) -> tuple[list[AnimalState], list[DeviceState]]:
        animals = [s for a in self.db.animals() if (s := self.animal_state(a["id"]))]
        devices = [s for d in self.db.devices() if (s := self.device_state(d["device_id"]))]
        return animals, devices

    def track(self, animal_id: int, since: int) -> list[dict]:
        rows = self.db.query(
            "SELECT fix_time, lat_e7, lon_e7, hacc_m, source, device_id FROM fix"
            " WHERE attributed_animal_id = ? AND fix_time >= ? ORDER BY fix_time", (animal_id, since))
        return [{"t": r["fix_time"], "lat": r["lat_e7"] / 1e7, "lon": r["lon_e7"] / 1e7,
                 "hacc": r["hacc_m"], "source": r["source"], "device": fmt_id(r["device_id"])} for r in rows]
