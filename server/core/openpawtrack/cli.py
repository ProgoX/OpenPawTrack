# SPDX-License-Identifier: AGPL-3.0-only
"""Command line: `openpawtrack run`, `openpawtrack device add|list|remove`."""

from __future__ import annotations

import argparse
import logging
import sys

from .config import Config
from .core import fmt_id
from .db import Database
from .web import _parse_id


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(prog="openpawtrack")
    ap.add_argument("-c", "--config", help="JSON config file (e.g. /data/options.json)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("run", help="run the core service")
    dev = sub.add_parser("device", help="manage trackers").add_subparsers(dest="dcmd", required=True)
    a = dev.add_parser("add", help="register a tracker and print its new key")
    a.add_argument("device_id", help="tracker ID in hex (shell: opt id)")
    a.add_argument("--name", default="")
    a.add_argument("--animal", default="")
    dev.add_parser("list")
    r = dev.add_parser("remove")
    r.add_argument("device_id")
    args = ap.parse_args(argv)

    cfg = Config.load(args.config)
    logging.basicConfig(level=getattr(logging, cfg.log_level.upper(), logging.INFO),
                        format="%(asctime)s %(levelname)-7s %(name)s: %(message)s")

    if args.cmd == "run":
        from .app import App
        App(cfg).run()
        return 0

    db = Database(cfg.db_path)
    if args.dcmd == "add":
        did = _parse_id(args.device_id)
        key = db.add_device(did, args.name or fmt_id(did), args.animal or None)
        print(f"Tracker {fmt_id(did)} registered. Enter this in the tracker's USB console:\n")
        print(f"  opt key {key.hex()}\n")
    elif args.dcmd == "list":
        for d in db.devices():
            print(f"{fmt_id(d['device_id'])}  {d['name']:<16} animal={d['animal'] or '-'}  "
                  f"batt={d['batt_mv'] or '-'} mV  last_seen={d['last_seen_at'] or '-'}")
    elif args.dcmd == "remove":
        db.remove_device(_parse_id(args.device_id))
    return 0


if __name__ == "__main__":
    sys.exit(main())
