# SPDX-License-Identifier: AGPL-3.0-only
"""Which tracker is on the animal right now? (architecture.md §4.4, decision D-04)"""

from __future__ import annotations

from dataclasses import dataclass


@dataclass
class DeviceView:
    device_id: int
    charging: bool
    last_seen_at: int | None
    last_motion_at: int | None
    last_unplugged_at: int | None


@dataclass
class Selection:
    active: int | None
    conflict: bool
    candidates: list[int]


def select_active(devices: list[DeviceView], now: int, stale_after_s: int = 1800) -> Selection:
    cands = [d for d in devices
             if not d.charging and d.last_seen_at is not None and now - d.last_seen_at <= stale_after_s]
    if not cands:
        return Selection(None, False, [])
    if len(cands) == 1:
        return Selection(cands[0].device_id, False, [cands[0].device_id])
    best = max(cands, key=lambda d: (d.last_motion_at or 0, d.last_unplugged_at or 0))
    return Selection(best.device_id, True, [d.device_id for d in cands])
