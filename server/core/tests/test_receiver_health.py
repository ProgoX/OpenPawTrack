# SPDX-License-Identifier: AGPL-3.0-only
"""Rui3Receiver when the module stops answering. Uses a fake serial port, runs everywhere."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from openpawtrack import receiver  # noqa: E402
from openpawtrack.receiver import NOT_RESPONDING, Rui3Receiver  # noqa: E402


class FakeModule:
    """Answers OK to every command while `answers` is set."""

    def __init__(self):
        self.answers, self.cmds, self.lines = True, [], []

    def write(self, data):
        self.cmds.append(data.decode().strip())
        if self.answers:
            self.lines.append(b"OK\r\n")

    def readline(self):
        return self.lines.pop(0) if self.lines else b""


def make(monkeypatch):
    clock = [0.0]

    def tick():
        clock[0] += 0.5
        return clock[0]
    monkeypatch.setattr(receiver.time, "time", tick)
    frames, states = [], []
    rx = Rui3Receiver("x", 115200, ["AT", "AT+PRECV=65534"], "home", frames.append, states.append)
    return rx, FakeModule(), frames, states


def test_loose_wire_is_reported_and_recovers(monkeypatch):
    rx, mod, frames, states = make(monkeypatch)
    assert rx._init_module(mod)
    rx._set_status("receiving")
    mod.answers = False
    rx._check(mod)
    rx._check(mod)
    assert states == ["receiving", NOT_RESPONDING]
    # frames still count while the commands get lost
    mod.lines.append(b"+EVT:RXP2P:-67:11:20DCBD\r\n")
    rx._check(mod)
    assert frames[0].data == bytes.fromhex("20DCBD") and rx.status == NOT_RESPONDING
    # back again: set up once more, because the module may have lost its power
    mod.answers, mod.cmds = True, []
    rx._check(mod)
    assert mod.cmds == ["AT", "AT", "AT+PRECV=65534"] and rx.status == "receiving"


def test_one_missed_answer_is_no_alarm(monkeypatch):
    rx, mod, _, states = make(monkeypatch)
    rx._set_status("receiving")
    mod.answers = False
    write = mod.write

    def second_time_ok(data):
        write(data)
        mod.answers = True
    mod.write = second_time_ok
    rx._check(mod)
    assert states == ["receiving"]


def test_module_that_never_answers(monkeypatch):
    rx, mod, _, _ = make(monkeypatch)
    mod.answers = False
    assert not rx._init_module(mod)


def test_frame_during_setup_is_kept(monkeypatch):
    rx, mod, frames, _ = make(monkeypatch)
    mod.lines.append(b"+EVT:RXP2P:-60:9:AABB\r\n")
    assert rx._init_module(mod)
    assert frames[0].data == b"\xaa\xbb"
