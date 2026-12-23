# SPDX-License-Identifier: AGPL-3.0-only
"""Search mode: from the request to the tracker's answer, without hardware."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from openpawtrack import protocol as p, receiver  # noqa: E402
from openpawtrack.config import MqttConfig  # noqa: E402
from openpawtrack.core import Core, RawFrame  # noqa: E402
from openpawtrack.db import Database  # noqa: E402
from openpawtrack.downlink import LONG_PREAMBLE, MAX_TRIES, RETRY_S, SHORT_PREAMBLE, Downlink  # noqa: E402
from openpawtrack.mqtt import Publisher  # noqa: E402
from openpawtrack.receiver import Rui3Receiver  # noqa: E402

S = p.State
T0 = 1_796_380_800
DEV = 0xA1


class World:
    """Server side with a clock and a list instead of the radio."""

    def __init__(self):
        self.now, self.air, self.seq = float(T0), [], 0
        self.db = Database(":memory:")
        self.key = self.db.add_device(DEV, "Minka A", "Minka")
        self.core = Core(self.db)
        self.dl = self.core.downlink = Downlink(self.db, lambda f, pre: self.air.append((f, pre)),
                                                clock=lambda: self.now)

    def uplink(self, msg):
        self.seq += 1
        res = self.core.handle(RawFrame(p.encode(self.key, DEV, self.seq, msg), -80, 5.0, "home", self.now))
        assert res.ok
        self.dl.on_uplink(DEV, res.message)
        return self.core.animal_state(res.animal.animal_id, int(self.now))

    def position(self, state=S(0)):
        return self.uplink(p.Position(S.MOVING | state, 3900, p.Fix(int(self.now), 481371540, 115754490, 6), 9, 4))

    def ack(self, state=S(0), result=p.CmdResult.OK):
        hdr, _ = p.decode(self.key, self.air[-1][0])
        return self.uplink(p.CmdAck(state, 3900, hdr.seq, result))

    def animal(self):
        return self.core.animal_state(self.db.animals()[0]["id"], int(self.now))


def test_start_and_stop():
    w = World()
    animal = w.position()
    assert animal.search == "idle"
    assert w.core.set_search(animal.animal_id, True)
    assert w.animal().search == "starting"
    w.dl.tick()
    frame, preamble = w.air[0]
    hdr, msg = p.decode(w.key, frame)
    assert preamble == LONG_PREAMBLE and hdr.direction == p.Direction.DOWNLINK and hdr.seq == 1
    assert msg.commands == [p.Command.search_start(1800, 5)]

    a = w.ack(S.SEARCH)
    assert a.search == "active" and a.mode == "searching"
    w.now += 100
    w.dl.tick()
    assert len(w.air) == 1  # answered: not sent again

    # while searching, the command waits for an uplink and follows it at once
    w.position(S.SEARCH)
    w.core.set_search(animal.animal_id, False)
    w.dl.tick()
    assert len(w.air) == 1 and w.animal().search == "stopping"
    w.position(S.SEARCH)
    assert len(w.air) == 2 and w.air[1][1] == SHORT_PREAMBLE
    assert p.decode(w.key, w.air[1][0])[1].commands == [p.Command.search_stop()]
    assert w.ack().search == "idle"


def test_the_same_frame_is_repeated_then_given_up():
    w = World()
    animal = w.position()
    w.core.set_search(animal.animal_id, True)
    for _ in range(MAX_TRIES * RETRY_S + 5):
        w.dl.tick()
        w.now += 1
    w.dl.tick()
    assert len(w.air) == MAX_TRIES and len({f for f, _ in w.air}) == 1
    assert w.animal().search == "failed"
    w.core.set_search(animal.animal_id, True)
    w.dl.tick()
    assert w.animal().search == "starting" and p.decode(w.key, w.air[-1][0])[0].seq == 2


def test_rejected_because_of_the_battery():
    w = World()
    w.core.set_search(w.position().animal_id, True)
    w.dl.tick()
    assert w.ack(result=p.CmdResult.REJECTED_BATTERY).search == "rejected"


def test_a_late_answer_to_an_old_command_does_not_count():
    w = World()
    animal = w.position()
    w.core.set_search(animal.animal_id, True)
    w.dl.tick()
    w.core.set_search(animal.animal_id, False)
    assert w.ack(S.SEARCH).search == "stopping"  # answers seq 1, but seq 2 is pending


def test_search_that_ended_unnoticed_gets_a_long_preamble():
    w = World()
    animal = w.position(S.SEARCH)
    w.now += 120
    w.core.set_search(animal.animal_id, False)
    w.dl.tick()
    assert w.air[-1][1] == LONG_PREAMBLE


def test_duty_cycle_limit():
    w = World()
    animal = w.position()
    for _ in range(60):
        w.core.set_search(animal.animal_id, True)
        w.dl.tick()
        w.now += 1
    assert sum(p.airtime_ms(len(f), preamble=n) for f, n in w.air) <= 3600 * 1000 * 0.09


def test_unknown_animal():
    assert not World().core.set_search(99, True)


def test_switch_in_home_assistant():
    w = World()
    animal = w.position()
    pub, sent, calls = Publisher(MqttConfig(), "test"), {}, []
    pub._pub = lambda topic, payload, retain=True: sent.__setitem__(topic, payload)
    pub.on_search = lambda animal_id, on: calls.append((animal_id, on))
    pub.publish_animal(animal)
    topic = sent["homeassistant/switch/openpawtrack_minka_search/config"]["command_topic"]
    pub.handle_search(topic, "ON")
    pub.handle_search(topic, "OFF")
    pub.handle_search(topic, "nonsense")
    pub.handle_search("openpawtrack/animal/other/search/set", "ON")
    assert calls == [(animal.animal_id, True), (animal.animal_id, False)]
    assert sent["openpawtrack/animal/minka/state"]["search"] == "idle"


def test_receiver_sends_and_returns_to_receiving(monkeypatch):
    clock = [0.0]

    def tick():
        clock[0] += 0.1
        return clock[0]
    monkeypatch.setattr(receiver.time, "time", tick)

    class Module:
        cmds, lines = [], []

        def write(self, data):
            cmd = data.decode().strip()
            self.cmds.append(cmd)
            self.lines.append(b"OK\r\n")
            if cmd.startswith("AT+PSEND"):
                self.lines += [b"", b"+EVT:TXP2P DONE\r\n"]

        def readline(self):
            return self.lines.pop(0) if self.lines else b""
    mod = Module()
    rx = Rui3Receiver("x", 115200, [], "home", lambda f: None)
    rx._transmit(mod, b"\xaa\xbb", 2500)
    assert mod.cmds == ["AT+PRECV=0", "AT+PPL=2500", "AT+IQINVER=1", "AT+PSEND=AABB",
                        "AT+PRECV=0", "AT+IQINVER=0", "AT+PPL=8", "AT+PRECV=65534"]


def _rest(w, state=S(0)):
    return w.uplink(p.Rest(state, 3900, 0, 30))


def test_locate_while_resting_stops_at_the_first_fix():
    from openpawtrack.downlink import LOCATE_S
    w = World()
    animal = w.position()
    _rest(w)
    assert w.core.locate(animal.animal_id)
    assert w.animal().locate == "locating" and w.animal().search == "idle"
    w.dl.tick()
    hdr, msg = p.decode(w.key, w.air[0][0])
    assert w.air[0][1] == LONG_PREAMBLE and msg.commands == [p.Command.search_start(LOCATE_S, 5)]
    a = w.ack(S.SEARCH)
    assert a.locate == "locating" and a.search == "idle"   # the switch stays off
    w.position(S.SEARCH)                                    # no new fix yet: keep going
    assert w.animal().locate == "locating" and len(w.air) == 1
    a = w.position(S.SEARCH | S.FIX_NEW)
    assert a.locate == "updated" and a.search == "idle"
    w.position(S.SEARCH)                                    # the stop follows the next uplink
    assert p.decode(w.key, w.air[-1][0])[1].commands == [p.Command.search_stop()]
    assert w.air[-1][1] == SHORT_PREAMBLE
    a = w.ack()
    assert a.locate == "updated" and a.search == "idle"


def test_locate_without_fix_ends_by_itself():
    from openpawtrack.downlink import LOCATE_S
    w = World()
    animal = w.position()
    assert w.core.locate(animal.animal_id)
    w.dl.tick()
    w.ack(S.SEARCH)
    w.now += LOCATE_S + 61
    w.dl.tick()
    assert w.animal().locate == "no_fix"


def test_locate_leaves_a_running_search_alone():
    w = World()
    animal = w.position()
    w.core.set_search(animal.animal_id, True)
    w.dl.tick()
    w.ack(S.SEARCH)
    assert not w.core.locate(animal.animal_id)
    assert w.animal().search == "active" and w.animal().locate == "idle"


def test_search_takes_over_a_locate():
    w = World()
    animal = w.position()
    w.core.locate(animal.animal_id)
    w.dl.tick()
    w.ack(S.SEARCH)
    w.core.set_search(animal.animal_id, True)
    assert w.animal().locate == "idle" and w.animal().search == "starting"
