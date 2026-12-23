# SPDX-License-Identifier: AGPL-3.0-only
"""Commands to the trackers (protocol.md §7.2, §7.3).

A tracker samples the channel every 9 s, so a command goes out with a preamble
of about 10 s: one sample always hits it. In search mode the tracker listens
all the time between its frames. Then the command follows an uplink directly,
with a short preamble.

"Locate" fetches one fresh position: a short search that is stopped again
as soon as the first new fix arrives. It works while the tracker rests too.
"""

from __future__ import annotations

import logging
import threading
import time
from collections import deque
from dataclasses import dataclass
from typing import Callable

from . import protocol as p

log = logging.getLogger(__name__)

LONG_PREAMBLE = 2500      # symbols of 4.096 ms; must match firmware/tracker/src/radio.c
SHORT_PREAMBLE = 16
RETRY_S = 25              # long command, its answer and a pause
MAX_TRIES = 6
GIVE_UP_S = 300           # searching tracker that is not heard any more
DUTY_LIMIT_MS = 3600 * 1000 * 9 // 100
SEARCH_S, SEARCH_INTERVAL_S = 1800, 5
LOCATE_S = 150           # the tracker ends a locate search by itself after this


@dataclass
class Pending:
    kind: str             # start | stop | led | locate | locate_stop
    dl_seq: int
    frame: bytes
    created: float
    next_at: float
    tries: int = 0


class Downlink:
    def __init__(self, db, transmit: Callable[[bytes, int], None],
                 on_change: Callable[[], None] = lambda: None, clock: Callable[[], float] = time.time):
        self.db, self.transmit, self.on_change, self.clock = db, transmit, on_change, clock
        self.lock = threading.RLock()
        self.pending: dict[int, Pending] = {}
        self.outcome: dict[int, str] = {}      # failed | rejected, until the next request
        self._sent: deque[tuple[float, float]] = deque()
        # locate per device: (phase, since); phase = locating | updated | no_fix | failed | rejected
        self.locates: dict[int, tuple[str, float]] = {}

    # ------------------------------------------------------------------
    def search(self, device_id: int, on: bool, duration_s: int = SEARCH_S,
               interval_s: int = SEARCH_INTERVAL_S) -> bool:
        cmd = p.Command.search_start(duration_s, interval_s) if on else p.Command.search_stop()
        with self.lock:
            self.locates.pop(device_id, None)   # a search takes over
        return self.request(device_id, "start" if on else "stop", cmd)

    def locate(self, device_id: int) -> bool:
        """One fresh position. False if a search is already running or being started."""
        with self.lock:
            job = self.pending.get(device_id)
            if self._searching(device_id) and device_id not in self.locates or job and job.kind == "start":
                return False
            if self.locate_status(device_id) == "locating":
                return True
            self.locates[device_id] = ("locating", self.clock())
        return self.request(device_id, "locate", p.Command.search_start(LOCATE_S, SEARCH_INTERVAL_S))

    def locate_status(self, device_id: int) -> str:
        """idle | locating | updated | no_fix | failed | rejected"""
        with self.lock:
            return self.locates.get(device_id, ("idle", 0))[0]

    def request(self, device_id: int, kind: str, cmd: p.Command) -> bool:
        dev = self.db.device(device_id)
        if dev is None:
            return False
        with self.lock:
            seq = dev.dl_seq + 1
            self.db.set_dl_seq(device_id, seq)
            now = self.clock()
            self.pending[device_id] = Pending(kind, seq, p.encode(dev.key, device_id, seq, p.Cmd([cmd])), now, now)
            self.outcome.pop(device_id, None)
        log.info("device %08x: command %s queued (seq %d)", device_id, kind, seq)
        self.on_change()
        return True

    def status(self, device_id: int, searching: bool) -> str:
        """idle | starting | active | stopping | failed | rejected"""
        with self.lock:
            job = self.pending.get(device_id)
            if job and job.kind in ("start", "stop"):
                return "starting" if job.kind == "start" else "stopping"
            if self.locates.get(device_id, ("idle", 0))[0] == "locating" or job and job.kind == "locate_stop":
                return "idle"   # a locate is not a search for the user
            return "active" if searching else self.outcome.get(device_id, "idle")

    # ------------------------------------------------------------------
    def on_uplink(self, device_id: int, msg) -> None:
        """Call for every accepted frame, right after it arrived."""
        stop = False
        with self.lock:
            state = getattr(msg, "state", 0)
            if (self.locate_status(device_id) == "locating" and isinstance(msg, p.Position)
                    and state & p.State.FIX_NEW and state & p.State.SEARCH):
                self.locates[device_id] = ("updated", self.clock())
                log.info("device %08x: locate got a fix", device_id)
                stop = True
            job = self.pending.get(device_id)
            if job is not None and isinstance(msg, p.CmdAck):
                if msg.cmd_seq == job.dl_seq:
                    del self.pending[device_id]
                    if msg.result != p.CmdResult.OK:
                        if job.kind == "locate":
                            self.locates[device_id] = ("rejected", self.clock())
                        else:
                            self.outcome[device_id] = "rejected"
                    elif job.kind == "locate" and self.locate_status(device_id) == "locating":
                        self.locates[device_id] = ("locating", self.clock())   # the tracker's window starts now
                    log.info("device %08x: command %s answered: %s", device_id, job.kind, msg.result.name)
                job = None
        if stop:
            self.request(device_id, "locate_stop", p.Command.search_stop())
            self.on_change()
            return
        with self.lock:
            job = self.pending.get(device_id)
            if job is None or isinstance(msg, p.CmdAck):
                return
            if getattr(msg, "state", 0) & p.State.SEARCH:
                self._send(device_id, job, SHORT_PREAMBLE)

    def tick(self) -> None:
        """Call about once per second."""
        changed, now = False, self.clock()
        with self.lock:
            for device_id, job in list(self.pending.items()):
                searching = self._searching(device_id)
                if job.tries >= MAX_TRIES and now >= job.next_at or now - job.created > GIVE_UP_S:
                    del self.pending[device_id]
                    if job.kind == "locate":
                        self.locates[device_id] = ("failed", now)
                    elif job.kind != "locate_stop":
                        self.outcome[device_id] = "failed"
                    log.warning("device %08x: no answer to command %s", device_id, job.kind)
                    changed = True
                elif not searching and now >= job.next_at:
                    self._send(device_id, job, LONG_PREAMBLE)
            for device_id, (phase, since) in list(self.locates.items()):
                if phase == "locating" and device_id not in self.pending and now - since > LOCATE_S + 60:
                    self.locates[device_id] = ("no_fix", now)
                    log.info("device %08x: locate ended without a fix", device_id)
                    changed = True
        if changed:
            self.on_change()

    def _searching(self, device_id: int) -> bool:
        rows = self.db.query("SELECT search, last_seen_at FROM device_status WHERE device_id = ?", (device_id,))
        # a search that ended unnoticed: the tracker samples again
        return bool(rows and rows[0]["search"] and self.clock() - (rows[0]["last_seen_at"] or 0) < 60)

    def _send(self, device_id: int, job: Pending, preamble: int) -> None:
        now = self.clock()
        air = p.airtime_ms(len(job.frame), preamble=preamble)
        while self._sent and now - self._sent[0][0] >= 3600:
            self._sent.popleft()
        if sum(ms for _, ms in self._sent) + air > DUTY_LIMIT_MS:
            log.warning("duty cycle limit reached, command waits")
            job.next_at = now + 60
            return
        self._sent.append((now, air))
        job.tries += 1
        job.next_at = now + (RETRY_S if preamble == LONG_PREAMBLE else 0)
        log.info("device %08x: sending command %s, try %d", device_id, job.kind, job.tries)
        self.transmit(job.frame, preamble)
