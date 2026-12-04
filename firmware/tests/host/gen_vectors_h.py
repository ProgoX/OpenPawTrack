#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Turn docs/test-vectors.json into a C header for the host unit test."""
import json
import pathlib
import sys

root = pathlib.Path(__file__).resolve().parents[3]
d = json.loads((root / "docs" / "test-vectors.json").read_text())
out = [f"/* generated from docs/test-vectors.json -- do not edit */",
       f"static const char *TV_KEY = \"{d['key_hex']}\";",
       f"static const uint32_t TV_DEVICE_ID = 0x{d['device_id']:08x}u;",
       f"static const uint32_t TV_PING_OFFSET_60 = {d['ping_slot_offset_ms_period60']}u;",
       "struct tv { const char *name; uint32_t seq; int downlink; const char *plain; const char *frame; int airtime; };",
       "static const struct tv TV[] = {"]
for v in d["vectors"]:
    dl = 1 if v["type"] in ("ACK", "CMD") else 0
    out.append(f"  {{\"{v['name']}\", {v['seq']}u, {dl}, \"{v['plaintext_hex']}\", \"{v['frame_hex']}\", "
               f"{round(v['airtime_ms_sf9'])}}},")
out.append("};")
pathlib.Path(sys.argv[1]).write_text("\n".join(out) + "\n")
