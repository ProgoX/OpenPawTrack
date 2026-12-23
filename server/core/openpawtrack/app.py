# SPDX-License-Identifier: AGPL-3.0-only
"""Wires receiver, core, MQTT and web server together."""

from __future__ import annotations

import logging
import queue
import signal
import threading

from . import __version__
from .config import Config
from .core import Core, RawFrame
from .db import Database
from .downlink import Downlink
from .mqtt import Publisher
from .receiver import Rui3Receiver, SimReceiver
from .web import WebServer

log = logging.getLogger(__name__)


class App:
    def __init__(self, cfg: Config):
        self.cfg = cfg
        self.db = Database(cfg.db_path)
        self.core = Core(self.db, cfg.stale_after_s)
        self.pub = Publisher(cfg.mqtt, __version__)
        self.frames: queue.Queue[RawFrame] = queue.Queue()
        self.stop_event = threading.Event()
        if cfg.serial_port == "sim":
            self.receiver = SimReceiver(self.db, cfg.sim_interval_s, cfg.sim_home_lat, cfg.sim_home_lon,
                                        cfg.receiver_id, self.frames.put)
        else:
            self.receiver = Rui3Receiver(cfg.serial_port, cfg.serial_baud, cfg.rui3_init,
                                         cfg.receiver_id, self.frames.put, self.pub.publish_receiver)
        self.core.downlink = Downlink(self.db, self.receiver.send, self.republish_all)
        self.pub.on_search = self.core.set_search
        self.pub.on_locate = self.core.locate
        self.web = WebServer(cfg.web_host, cfg.web_port, self.core, self.republish_all,
                             lambda: getattr(self.receiver, "status", "?"), cfg.web_allowed_ips)

    def republish_all(self) -> None:
        animals, devices = self.core.all_states()
        for d in devices:
            self.pub.publish_device(d)
        for a in animals:
            self.pub.publish_animal(a)

    def process_one(self, timeout: float = 0.5) -> None:
        self.core.downlink.tick()
        try:
            raw = self.frames.get(timeout=timeout)
        except queue.Empty:
            return
        res = self.core.handle(raw)
        if res.ok:
            if res.device:
                self.core.downlink.on_uplink(res.device.device_id, res.message)
                if res.animal:  # the command may just have been answered
                    res.animal = self.core.animal_state(res.animal.animal_id)
            if res.device:
                self.pub.publish_device(res.device)
            if res.animal:
                self.pub.publish_animal(res.animal)

    def run(self) -> None:
        log.info("OpenPawTrack core %s starting (db %s, receiver %s)", __version__, self.cfg.db_path,
                 self.cfg.serial_port)
        self.pub.receiver_id = self.cfg.receiver_id
        self.pub.receiver_status = getattr(self.receiver, "status", "starting")
        self.pub.start(self.core)
        self.web.start()
        self.receiver.start()
        for sig in (signal.SIGINT, signal.SIGTERM):
            signal.signal(sig, lambda *_: self.stop_event.set())
        while not self.stop_event.is_set():
            self.process_one()
        log.info("stopping")
        self.receiver.stop_event.set()
        self.web.stop()
        self.pub.stop()
