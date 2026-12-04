# SPDX-License-Identifier: AGPL-3.0-only
"""LiPo voltage -> state of charge (rough, resting voltage, room temperature)."""

_CURVE = [  # (mV, %)
    (3300, 0), (3610, 5), (3690, 10), (3710, 15), (3730, 20), (3750, 25),
    (3770, 30), (3790, 35), (3800, 40), (3820, 45), (3840, 50), (3850, 55),
    (3870, 60), (3910, 65), (3950, 70), (3980, 75), (4020, 80), (4080, 85),
    (4110, 90), (4150, 95), (4200, 100),
]


def percent(mv: int | None) -> int | None:
    if mv is None:
        return None
    if mv <= _CURVE[0][0]:
        return 0
    for (v0, p0), (v1, p1) in zip(_CURVE, _CURVE[1:]):
        if mv <= v1:
            return round(p0 + (p1 - p0) * (mv - v0) / (v1 - v0))
    return 100
