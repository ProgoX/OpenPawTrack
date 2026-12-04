# SPDX-License-Identifier: AGPL-3.0-only
"""Rui3Receiver against a fake RAK3172 on a pseudo-terminal."""
import os
import pathlib
import pty
import sys
import threading
import time
import tty

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from openpawtrack import protocol as p  # noqa: E402
from openpawtrack.receiver import Rui3Receiver  # noqa: E402


def test_rui3_receiver_over_pty():
    master, slave = pty.openpty()
    tty.setraw(slave)
    port = os.ttyname(slave)
    got, cmds = [], []
    key = bytes(range(16))
    frame = p.encode(key, 0xA1, 7, p.Rest(p.State.TIME_VALID, 3900, 12, 99))

    def fake_module():
        buf = b""
        init = ["AT", "AT+PRECV=65534"]
        while len(cmds) < len(init):
            buf += os.read(master, 256)
            while b"\r\n" in buf:
                line, buf = buf.split(b"\r\n", 1)
                cmds.append(line.decode())
                os.write(master, b"OK\r\n")
        time.sleep(0.2)
        os.write(master, f"+EVT:RXP2P:-77:6:{frame.hex().upper()}\r\n".encode())

    t = threading.Thread(target=fake_module, daemon=True)
    t.start()
    rx = Rui3Receiver(port, 115200, ["AT", "AT+PRECV=65534"], "test", got.append)
    rx.start()
    deadline = time.time() + 5
    while not got and time.time() < deadline:
        time.sleep(0.05)
    rx.stop_event.set()
    assert cmds == ["AT", "AT+PRECV=65534"]
    assert got and got[0].data == frame and got[0].rssi == -77 and got[0].snr == 6.0
    assert rx.status == "receiving"
