# SPDX-License-Identifier: AGPL-3.0-only
"""SQLite storage. One connection shared between threads, guarded by a lock."""

from __future__ import annotations

import os
import secrets
import sqlite3
import threading
import time
from dataclasses import dataclass

SCHEMA = """
CREATE TABLE IF NOT EXISTS animal (
    id          INTEGER PRIMARY KEY,
    name        TEXT NOT NULL UNIQUE,
    home_lat_e7 INTEGER,
    home_lon_e7 INTEGER
);
CREATE TABLE IF NOT EXISTS device (
    device_id   INTEGER PRIMARY KEY,
    name        TEXT NOT NULL,
    animal_id   INTEGER REFERENCES animal(id) ON DELETE SET NULL,
    key         BLOB NOT NULL,
    ul_seq      INTEGER NOT NULL DEFAULT -1,
    dl_seq      INTEGER NOT NULL DEFAULT 0,
    created_at  INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS device_status (
    device_id         INTEGER PRIMARY KEY REFERENCES device(device_id) ON DELETE CASCADE,
    batt_mv           INTEGER,
    temp_c            REAL,
    charging          INTEGER NOT NULL DEFAULT 0,
    moving            INTEGER NOT NULL DEFAULT 0,
    search            INTEGER NOT NULL DEFAULT 0,
    home              INTEGER NOT NULL DEFAULT 0,
    last_seen_at      INTEGER,
    last_motion_at    INTEGER,
    last_unplugged_at INTEGER,
    last_rssi         INTEGER,
    last_snr          REAL,
    last_type         TEXT
);
CREATE TABLE IF NOT EXISTS uplink (
    id          INTEGER PRIMARY KEY,
    device_id   INTEGER NOT NULL,
    seq         INTEGER NOT NULL,
    type        TEXT NOT NULL,
    state       INTEGER NOT NULL,
    batt_mv     INTEGER,
    rssi        INTEGER,
    snr         REAL,
    receiver_id TEXT,
    received_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS uplink_dev_time ON uplink(device_id, received_at);
CREATE TABLE IF NOT EXISTS fix (
    device_id   INTEGER NOT NULL,
    fix_time    INTEGER NOT NULL,
    lat_e7      INTEGER NOT NULL,
    lon_e7      INTEGER NOT NULL,
    hacc_m      INTEGER NOT NULL,
    source      TEXT NOT NULL,
    attributed_animal_id INTEGER,
    received_at INTEGER NOT NULL,
    PRIMARY KEY (device_id, fix_time)
);
CREATE INDEX IF NOT EXISTS fix_animal_time ON fix(attributed_animal_id, fix_time);
CREATE TABLE IF NOT EXISTS activity (
    device_id   INTEGER NOT NULL,
    received_at INTEGER NOT NULL,
    counter     INTEGER NOT NULL,
    PRIMARY KEY (device_id, received_at)
);
"""

# Columns added after the first release; Database adds them to existing files.
STATUS_COLUMNS = {
    "mode": "TEXT",              # active | resting | charging | searching
    "still_since": "INTEGER",    # last motion, as exactly as the frames tell
    "sats": "INTEGER",           # of the last GPS fix
    "ttff_s": "INTEGER",
    "fw": "TEXT",
    "e_gps": "REAL",             # mAh since unplugged, from the last STATUS
    "e_tx": "REAL",
    "e_base": "REAL",
    "battery_h": "INTEGER",
    "fix_ok": "INTEGER",
    "fix_fail": "INTEGER",
    "temp_at": "INTEGER",        # when temp_c was received
}


@dataclass
class Device:
    device_id: int
    name: str
    animal_id: int | None
    key: bytes
    ul_seq: int
    dl_seq: int


class Database:
    def __init__(self, path: str):
        self.path = path
        new = path != ":memory:" and not os.path.exists(path)
        self.conn = sqlite3.connect(path, check_same_thread=False)
        self.conn.row_factory = sqlite3.Row
        self.conn.execute("PRAGMA foreign_keys = ON")
        if path != ":memory:":
            self.conn.execute("PRAGMA journal_mode = WAL")
        self.lock = threading.RLock()
        with self.lock:
            self.conn.executescript(SCHEMA)
            have = {r["name"] for r in self.conn.execute("PRAGMA table_info(device_status)")}
            for name, sql_type in STATUS_COLUMNS.items():
                if name not in have:
                    self.conn.execute(f"ALTER TABLE device_status ADD COLUMN {name} {sql_type}")
            self.conn.commit()
        if new:
            os.chmod(path, 0o600)  # holds device keys

    # ---- generic helpers -------------------------------------------------
    def query(self, sql: str, args: tuple = ()) -> list[sqlite3.Row]:
        with self.lock:
            return self.conn.execute(sql, args).fetchall()

    def execute(self, sql: str, args: tuple = ()) -> sqlite3.Cursor:
        with self.lock:
            cur = self.conn.execute(sql, args)
            self.conn.commit()
            return cur

    # ---- animals ---------------------------------------------------------
    def get_or_create_animal(self, name: str) -> int:
        with self.lock:
            row = self.conn.execute("SELECT id FROM animal WHERE name = ?", (name,)).fetchone()
            if row:
                return row["id"]
            cur = self.conn.execute("INSERT INTO animal(name) VALUES (?)", (name,))
            self.conn.commit()
            return cur.lastrowid

    def animals(self) -> list[sqlite3.Row]:
        return self.query("SELECT * FROM animal ORDER BY name")

    # ---- devices ---------------------------------------------------------
    def add_device(self, device_id: int, name: str, animal: str | None,
                   key: bytes | None = None) -> bytes:
        """Register a tracker. Returns its (new) key. Re-adding an ID replaces the key."""
        key = key or secrets.token_bytes(16)
        animal_id = self.get_or_create_animal(animal) if animal else None
        with self.lock:
            self.conn.execute(
                """INSERT INTO device(device_id, name, animal_id, key, ul_seq, dl_seq, created_at)
                   VALUES (?, ?, ?, ?, -1, 0, ?)
                   ON CONFLICT(device_id) DO UPDATE SET
                     name = excluded.name, animal_id = excluded.animal_id,
                     key = excluded.key, ul_seq = -1, dl_seq = 0""",
                (device_id, name, animal_id, key, int(time.time())))
            self.conn.execute("INSERT OR IGNORE INTO device_status(device_id) VALUES (?)", (device_id,))
            self.conn.commit()
        return key

    def remove_device(self, device_id: int) -> None:
        self.execute("DELETE FROM device WHERE device_id = ?", (device_id,))

    def device(self, device_id: int) -> Device | None:
        rows = self.query("SELECT * FROM device WHERE device_id = ?", (device_id,))
        if not rows:
            return None
        r = rows[0]
        return Device(r["device_id"], r["name"], r["animal_id"], bytes(r["key"]), r["ul_seq"], r["dl_seq"])

    def devices(self) -> list[sqlite3.Row]:
        return self.query(
            """SELECT d.device_id, d.name, d.animal_id, a.name AS animal, s.*
               FROM device d LEFT JOIN animal a ON a.id = d.animal_id
               LEFT JOIN device_status s ON s.device_id = d.device_id
               ORDER BY d.name""")

    def set_dl_seq(self, device_id: int, seq: int) -> None:
        self.execute("UPDATE device SET dl_seq = ? WHERE device_id = ?", (seq, device_id))

    def set_ul_seq(self, device_id: int, seq: int) -> None:
        self.execute("UPDATE device SET ul_seq = ? WHERE device_id = ?", (seq, device_id))
