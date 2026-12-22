# OpenPawTrack Radio Protocol — Version 1

Status: **draft for M0**. This document is normative. The executable reference
is [`server/core/openpawtrack/protocol.py`](../server/core/openpawtrack/protocol.py);
byte-exact examples are in [`test-vectors.json`](test-vectors.json). Firmware and
server MUST reproduce every test vector.

The key words MUST, SHOULD and MAY are used as in RFC 2119.

---

## 1. Overview

A star network: one or more **trackers** (on the cat) talk to one or more
**receivers** (at home), which hand raw frames to the **core service**. Only the
core service holds keys; receivers never decrypt.

```
tracker ──LoRa──► receiver ──USB/serial──► receiver bridge ──MQTT──► core service
   ▲                                                                     │
   └──────────────── downlink (ACK / CMD) ◄──────────────────────────────┘
```

Three traffic patterns:

| Pattern | Who sends | When |
|---|---|---|
| Uplink | tracker | every cycle (normal: 10 min, search: 5 s, charging: 30 min) |
| RX1 downlink (`ACK`) | server | exactly 1 s after an uplink that has `ACK_REQ` set |
| Command (`CMD`) | server | any time, with a long preamble that the tracker's channel sampling catches (§7.2) |

## 2. Physical layer

| Parameter | Value |
|---|---|
| Frequency | **869.525 MHz** (ETSI EN 300 220 sub-band "g3", 869.40–869.65 MHz) |
| Bandwidth | 125 kHz |
| Spreading factor | **SF9** |
| Coding rate | 4/5 |
| Header | explicit |
| PHY CRC | on |
| Preamble | 8 symbols uplink; downlink **2500 symbols** (10.24 s) for a sampling tracker, **16 symbols** for `ACK` and in search mode |
| Sync word | **0x12** (LoRa "private"; SX126x register value 0x1424) |
| IQ | normal for uplink, **inverted for downlink** |
| Tracker TX power | 14 dBm default, configurable up to 22 dBm |
| Regulatory limit | 500 mW ERP (27 dBm), **10 % duty cycle** |
| Implementation duty limit | **9 %** over any rolling 60 min, enforced by every transmitter |

Notes:

- The private sync word makes most LoRaWAN traffic (public sync word 0x34),
  including TTN RX2 downlinks on the same frequency, invisible at the PHY.
- Inverted IQ on downlinks means trackers do not hear each other's uplinks
  and receivers do not hear downlinks.
- The 2-bit `profile` field in the header (§3) is reserved for future radio
  profiles (e.g. an SF11 long-range fallback). Version 1 defines only
  profile 0 = the table above.

### Airtime (SF9/125 kHz, CR 4/5, 8-symbol preamble)

| Frame | Bytes | Airtime |
|---|---|---|
| `REST`, `HEARTBEAT`, `CMD_ACK` | 18–21 | 185 ms |
| `POSITION`, `STATUS` | 33 | 247 ms |
| `BACKLOG` (6 entries) | 95 | 534 ms |
| `ACK` (no commands) | 24 | 206 ms (239 ms with 16-symbol preamble) |

Search mode (`POSITION` every 5 s) uses 247/5000 = **4.9 %** duty cycle. At the
minimum interval of 3 s it uses 8.2 %.

## 3. Frame format

All multi-byte integers are **little-endian**.

```
 0        1                5                9    9+1          n-4       n
+--------+----------------+----------------+=====+============+---------+
| b0     | device_id      | seq            |type | body       |  MIC    |
| 1 B    | u32            | u32            | 1 B | 0..N B     |  4 B    |
+--------+----------------+----------------+=====+============+---------+
 \__________ header, 9 B, cleartext ______/ \__ encrypted ____/
             authenticated as AAD
```

**b0**

| Bits | Field | Value |
|---|---|---|
| 7..5 | version | `1` |
| 4 | direction | `0` = uplink (tracker → server), `1` = downlink |
| 3..2 | profile | `0` (see §2) |
| 1..0 | reserved | MUST be `0`; frames with other values MUST be dropped |

**device_id** — 4-byte unique tracker ID. Default: the low 32 bits of the
nRF52840 `FICR.DEVICEID`. MAY be overridden at provisioning.

**seq** — frame counter, see §4.3.

Maximum frame length: **120 bytes**. Unknown versions MUST be dropped silently
(log only).

## 4. Security

### 4.1 Algorithm

**AES-128-CCM** (RFC 3610) with:

- MIC length M = **4 bytes**
- length field L = 2 → **13-byte nonce**
- AAD = the 9-byte header
- plaintext = `type` byte followed by `body`

### 4.2 Nonce

```
nonce = device_id (u32 LE) | seq (u32 LE) | direction (u8) | 00 00 00 00
```

Uplink and downlink use **independent counters**. The direction byte keeps
their nonces apart even when both counters have the same value.

### 4.3 Counters and replay protection

- The tracker owns the **uplink** counter, the core service owns a **downlink**
  counter per device. Both start at 0 after (re)keying and MUST strictly
  increase with every *new* frame.
- A receiver of a frame (core service for uplinks, tracker for downlinks) MUST
  reject any frame whose `seq` is ≤ the last accepted `seq` for that device and
  direction.
- **Retransmission of an identical frame** (same seq, same bytes) is allowed
  and is how the server repeats a `CMD`. The tracker drops the duplicate as a
  replay, but re-sends its `CMD_ACK` if it already executed that `seq`
  (see §7.3).
- **Persistence:** the tracker writes its uplink counter to flash every 64
  frames. After a reboot it resumes at `stored + 64`. The core service persists
  both counters after each accepted or sent frame.
- If a counter would reach 2³²−1, the device MUST stop transmitting and require
  re-keying. This cannot happen in practice (it would take ~680 years at
  5-second intervals).

### 4.4 Keys and provisioning

- One random 128-bit key per tracker, generated by the core service with a
  CSPRNG.
- The key is transferred **only over a wire**: the USB shell (prototype) or the
  dock's pogo pins (V1). Never over the air.
- Setting a new key resets both counters to 0 on both sides.
- The tracker stores the key in internal flash. Readout protection (APPROTECT)
  SHOULD be enabled in release builds.

### 4.5 What is not protected

The header is cleartext, so an eavesdropper sees device IDs, frame sizes and
timing. Positions, battery levels, commands and message types are encrypted.
This trade-off is accepted.

## 5. Common fields

### 5.1 Time

Unix seconds, UTC, `u32`. The tracker's time source is GPS. Without a GPS fix
it is synchronised by the `ACK` time field (§6.1). The `TIME_VALID` state bit
tells the server whether the tracker's clock can be trusted.

### 5.2 Coordinates

`lat_e7` and `lon_e7` are `i32` in units of 10⁻⁷ degrees (WGS84).
`0x7FFFFFFF` means unknown (no fix since boot).

### 5.3 State byte (every uplink)

| Bit | Name | Meaning |
|---|---|---|
| 0 | `ACK_REQ` | the tracker opens an RX1 window after this frame |
| 1 | `CHARGING` | external power present |
| 2 | `MOVING` | motion detected within `REST_THRESHOLD` (default 600 s) |
| 3 | `SEARCH` | search mode active |
| 4 | `FIX_NEW` | the fix in this frame was acquired in this cycle |
| 5 | `BACKLOG_PENDING` | unacknowledged fixes are stored |
| 6 | `TIME_VALID` | tracker clock is synchronised (GPS or `ACK`) |
| 7 | `HOME` | the tracker considers itself at home (§7.4) and skipped the GPS attempt |

### 5.4 Battery byte (every uplink)

`batt = round((mV − 2500) / 10)`, clamped to 0..255, which covers
2500–5050 mV. The server converts voltage to percent using a LiPo discharge
curve.

### 5.5 Temperature byte (`HEARTBEAT`, `STATUS`, optional in `POSITION`, `REST`)

`temp = round((°C + 40) × 2)`, clamped to 0..254, which covers −40 to +87 °C
in 0.5 °C steps. `0xFF` = unknown. The source is the nRF52840's on-die
temperature sensor. It reads the device temperature, which is a mix of fur
microclimate and ambient air, not the cat's body temperature or the weather.

### 5.6 Activity counter (`POSITION`, `REST`)

`activity` is a `u16` counter of **cumulative active time in 5-second units**.
It wraps at 2¹⁶ (≈ 91 h). The tracker counts a 5-second window as active when
the accelerometer reported motion above the activity threshold in it. The
server computes active time as `((cur − prev) mod 2¹⁶) × 5 s` between two
received frames, so lost frames lose no activity as long as the gap is shorter
than 91 h. The counter is kept in RAM and restarts at 0 after a reboot; the
server detects the restart from the uplink counter jump (§4.3).

## 6. Messages

The first plaintext byte is the type. Bodies have a fixed length unless stated
otherwise. Frames with a wrong body length MUST be dropped.

### 6.0 Type overview

| Type | Dir | Name | Body | Frame |
|---|---|---|---|---|
| `0x01` | ↑ | `POSITION` | 19 (+1) | 33 (34) |
| `0x02` | ↑ | `REST` | 6 (+1) | 20 (21) |
| `0x03` | ↑ | `HEARTBEAT` | 6 | 20 |
| `0x04` | ↑ | `BACKLOG` | 3 + 13·n (n = 1..6) | 30..95 |
| `0x05` | ↑ | `STATUS` | 19 | 33 |
| `0x06` | ↑ | `CMD_ACK` | 7 | 21 |
| `0x81` | ↓ | `ACK` | 10 + commands | 24+ |
| `0x82` | ↓ | `CMD` | commands | 16+ |

A type sent in the wrong direction MUST be dropped.

### 6.1 Uplink

**`POSITION` (0x01)** — normal or search-mode report.

| Off | Size | Field |
|---|---|---|
| 0 | 1 | state |
| 1 | 1 | batt |
| 2 | 2 | `activity` (u16, §5.6) |
| 4 | 4 | `fix_time` (u32) |
| 8 | 4 | `lat_e7` (i32) |
| 12 | 4 | `lon_e7` (i32) |
| 16 | 1 | `hacc_m`: horizontal accuracy in m, 255 = ≥255 / unknown |
| 17 | 1 | `sats`: satellites used |
| 18 | 1 | `ttff_s`: time to fix in this cycle, 255 = timeout |
| 19 | 1 | `temp` (§5.5), optional |

If `FIX_NEW` is not set, the GPS attempt failed this cycle and the fields carry
the **last known fix**. `fix_time` then shows its age. If `HOME` is set, no
GPS attempt was made and the server uses the configured home position.

**`REST` (0x02)** — the cat is resting, no GPS attempt was made.

| Off | Size | Field |
|---|---|---|
| 0 | 1 | state |
| 1 | 1 | batt |
| 2 | 2 | `activity` (u16, §5.6) |
| 4 | 2 | `rest_min` (u16): minutes since the last motion, saturating |
| 6 | 1 | `temp` (§5.5), optional |

The optional `temp` byte at the end of `POSITION` and `REST` is sent by
firmware 0.8 and later, so the temperature is never older than one report. A
receiver MUST accept both lengths and MUST NOT accept any other.

**`HEARTBEAT` (0x03)** — sent while charging.

| Off | Size | Field |
|---|---|---|
| 0 | 1 | state |
| 1 | 1 | batt |
| 2 | 1 | `charge`: 0 not charging, 1 charging, 2 full, 3 fault (includes "inhibited: too cold") |
| 3 | 1 | `temp` (§5.5) |
| 4 | 1 | `fw_major` |
| 5 | 1 | `fw_minor` |

**`BACKLOG` (0x04)** — stored fixes sent later (store-and-forward, §8).

| Off | Size | Field |
|---|---|---|
| 0 | 1 | state |
| 1 | 1 | batt |
| 2 | 1 | `n` = 1..6 |
| 3 | 13·n | n × `{fix_time u32, lat_e7 i32, lon_e7 i32, hacc_m u8}` |

**`STATUS` (0x05)** — energy accounting since the tracker was last unplugged (or
rebooted). Sent every `STATUS_INTERVAL` (default 6 h) on battery, when external
power is connected (the totals of the run that just ended) and on `GET_STATUS`. Energy values are in units
of **0.01 mAh**, all fields `u16`, saturating.

| Off | Size | Field |
|---|---|---|
| 0 | 1 | state |
| 1 | 1 | batt |
| 2 | 1 | `temp` (§5.5) |
| 3 | 2 | `e_gps` |
| 5 | 2 | `e_tx` |
| 7 | 2 | `e_rx` |
| 9 | 2 | `e_ble` |
| 11 | 2 | `e_base`: sleep plus MCU baseline |
| 13 | 2 | `uptime_h` |
| 15 | 2 | `fix_ok`: successful GPS attempts |
| 17 | 2 | `fix_fail`: timed-out GPS attempts |

**`CMD_ACK` (0x06)** — confirms a downlink `CMD`, or commands carried in an
`ACK`.

| Off | Size | Field |
|---|---|---|
| 0 | 1 | state |
| 1 | 1 | batt |
| 2 | 4 | `cmd_seq`: downlink seq of the frame that carried the commands |
| 6 | 1 | `result`: 0 OK, 1 unknown command, 2 rejected (battery), 3 invalid parameter |

When a frame carries several commands, `result` is the first non-OK result, or
OK.

### 6.2 Downlink

**`ACK` (0x81)** — sent only in the RX1 window (§7.1).

| Off | Size | Field |
|---|---|---|
| 0 | 4 | `ack_seq`: uplink seq being acknowledged |
| 4 | 4 | `time_s`: server UTC at the **start of this frame's preamble** |
| 8 | 2 | `time_ms`: milliseconds part, 0..999 |
| 10 | … | optional commands (TLV, §6.3) |

The tracker sets its clock from `time_s`/`time_ms` plus the known airtime up to
the end of the header, and sets `TIME_VALID`. A GPS fix takes precedence over
`ACK` time.

**`CMD` (0x82)** — sent only in a ping slot (§7.2). Body: one or more
commands (TLV).

### 6.3 Commands (TLV)

Each command is `id (u8) | len (u8) | value (len bytes)`. Unknown IDs MUST be
skipped using `len` and answered with result 1.

| ID | Name | Value |
|---|---|---|
| `0x01` | `SEARCH_START` | `duration_s` u16 (default 1800), `interval_s` u8 (default 5, minimum 3; the tracker raises it if its duty cycle needs that) |
| `0x02` | `SEARCH_STOP` | — |
| `0x03` | `SET_PARAM` | `param` u8, `value` u32 |
| `0x04` | `GET_STATUS` | — (the tracker answers with `STATUS`) |
| `0x05` | `REBOOT` | magic u16 = `0xB007` |
| `0x06` | `LED` | `duration_s` u16, `pattern` u8: 0 off, 1 slow blink (1 Hz), 2 fast blink (4 Hz), 3 steady. Rejected with result 2 below `SEARCH_MIN_BATT_MV` unless `pattern` = 0 |

**Parameters** (persisted in tracker flash):

| ID | Name | Default | Unit |
|---|---|---|---|
| `0x01` | `NORMAL_INTERVAL_S` | 600 | s |
| `0x02` | `REST_THRESHOLD_S` | 600 | s |
| `0x03` | `PING_PERIOD_S` | 60 | s |
| `0x04` | `GPS_TIMEOUT_S` | 45 | s (maximum; the adaptive logic only shortens it) |
| `0x05` | `HEARTBEAT_INTERVAL_S` | 1800 | s |
| `0x06` | `TX_POWER_DBM` | 14 | dBm |
| `0x07` | `SEARCH_MIN_BATT_MV` | 3600 | mV (≈20 %); below it `SEARCH_START` is rejected |
| `0x08` | `STATUS_INTERVAL_S` | 21600 | s |
| `0x09` | `SEARCH_BLE` | 1 | 0/1: BLE advertising during search |
| `0x0A` | `HOME_RSSI_DBM` | 0 | i32 as u32 (two's complement); 0 = home detection off (§7.4) |

## 7. Timing

### 7.1 RX1 window (after an uplink)

- When `ACK_REQ` is set, the tracker opens its receiver at
  **T_end + 1000 ms − 10 ms**, where T_end is the end of its own transmission.
  It waits for a preamble with a timeout of 24 symbols (~98 ms) and, once a
  preamble is detected, receives the whole frame.
- The server transmits the `ACK` so that its preamble starts at exactly
  **T_end + 1000 ms**. The receiver schedules this locally (§9), so host
  latency does not matter as long as the frame is handed over within ~900 ms.
- The server MUST answer every authenticated uplink that has `ACK_REQ` set and
  is not a replay, unless its own duty-cycle budget is exhausted.

`ACK_REQ` policy (tracker):

| State | `ACK_REQ` |
|---|---|
| Normal (`POSITION`, `REST`), `BACKLOG`, `STATUS`, `CMD_ACK` | always |
| Search-mode `POSITION` | every 12th frame (≈ once per minute) |
| `HEARTBEAT` while charging | always |

### 7.2 Commands at any time (channel sampling)

- Outside search mode the tracker samples the channel on its own: **50 ms of
  reception, then 9 s of sleep** (SX126x RX duty cycle). It costs about
  0.9 mAh per day.
- The server sends a `CMD` with a preamble of **2500 symbols (10.24 s)**. That is
  longer than one sampling period including the tolerance of the radio's RC
  oscillator, so one sample always hits the preamble. The tracker then stays in
  reception until the frame is complete. Both sides MUST configure the same
  preamble length.
- No common clock is needed, and the stock RUI3 firmware of the RAK3172 can
  send it. The receiver hears no uplinks while it is sending.
- **In search mode** the tracker receives all the time between its own frames.
  The server MUST then send a command directly after an uplink, with a
  16-symbol preamble.
- One command costs 10.4 s of airtime. The 9 % limit allows about 30 per hour.

> This replaces the ping slots of the first draft (one window per minute, timed
> by GPS or `ACK`). They needed a custom receiver firmware with precisely timed
> transmissions. `ping_slot_offset_ms` stays in the reference codec, but
> nothing uses it.

### 7.3 Command delivery

1. The core service sends the `CMD` as described in §7.2.
2. The tracker executes the commands and answers with `CMD_ACK`
   (`cmd_seq` = downlink seq) after 500 ms, subject to its duty cycle.
3. Without a `CMD_ACK`, the server repeats the **identical** frame every 25 s, up
   to 6 times in total, then reports the command as failed.
4. A tracker that receives a frame with a `seq` equal to the last executed one
   re-sends `CMD_ACK` without executing again.

### 7.4 Home detection (power saving at home)

When `HOME_RSSI_DBM` ≠ 0, the tracker measures the RSSI of every `ACK` it
receives. If the last `ACK` was received within the current cycle with
RSSI ≥ `HOME_RSSI_DBM`, the tracker is "at home". In the next normal cycle it
skips the GPS attempt and sends `POSITION` with `HOME` set and the last known
fix. Home detection never applies in search mode. The server derives the
threshold from the uplink RSSI that the receiver measures while the tracker
sits in the dock: dock RSSI + (receiver TX power − tracker TX power) − 10 dB
margin. The link is roughly symmetric. A web UI helper does this, and the
result goes to the tracker with `SET_PARAM`.

## 8. Store-and-forward

- The tracker keeps a ring buffer of fixes (at least 1024 entries, ~13 KB in
  internal flash). Every fresh fix in normal mode enters as **unacknowledged**.
  Search-mode fixes are best effort and are not buffered.
- An `ACK` whose `ack_seq` matches a `POSITION` or `BACKLOG` uplink marks the
  fixes it carried as acknowledged.
- Link state: after **3 consecutive** frames with `ACK_REQ` and no `ACK`, the
  tracker switches to `LINK_LOST`. It keeps sending normal uplinks (they act
  as probes). The first `ACK` switches it back to `LINK_UP`.
- In `LINK_UP` with a non-empty backlog, the tracker sends up to **2 `BACKLOG`
  frames per normal cycle**, at least 5 s apart, **newest first**, each with up
  to 6 fixes, and sets `BACKLOG_PENDING`.
- If the buffer overflows, the oldest entries are dropped.
- The server deduplicates fixes by `(device_id, fix_time)`.

## 9. Receiver interface (serial)

Receivers are dumb radios with a precise local clock. The bridge talks to them
over USB serial at 115200 baud 8N1 with line-based ASCII; lines end in `\n`.
Hex is lowercase. `t_us` is the receiver's monotonic microsecond clock (u64).

Receiver → host:

| Line | Meaning |
|---|---|
| `READY <fw_version>` | after boot |
| `RX <t_us> <rssi_dbm> <snr_db> <hex>` | frame received; `t_us` = end of reception |
| `TXDONE <id> <t_us>` | transmission finished; `t_us` = start of preamble |
| `TXERR <id> <reason>` | `late`, `duty`, `busy` or `invalid` |
| `TIME <t_us>` | answer to `SYNC` |
| `LOG <text>` | free-form diagnostics |

Host → receiver:

| Line | Meaning |
|---|---|
| `TXAT <id> <t_us> <hex>` | transmit `hex` with the preamble starting at receiver time `t_us` (downlink settings: 16-symbol preamble, inverted IQ), then return to RX |
| `SYNC` | request the current receiver time |

- For RX1: `t_tx = t_rx_end + 1 000 000`.
- For ping slots the bridge maps UTC to receiver time using `SYNC`
  (round-trip-compensated, repeated every 60 s).
- The receiver enforces the 9 % duty limit itself and answers `TXERR duty`.

> M1 can use the stock RAK RUI3 AT firmware in P2P receive mode, because M1
> needs no timed downlinks. Downlinks (from M3/M4) need the custom receiver
> firmware described here.

## 10. Versioning and extensibility

- A new incompatible frame layout increments `version`.
- New message types, commands and parameters MAY be added within version 1.
  Implementations MUST drop unknown types and skip unknown commands.
- Radio profiles 1–3 are reserved.

## 11. Duty-cycle budget (per hour, single tracker)

| Mode | Tracker airtime | Server airtime |
|---|---|---|
| Normal (6 × `POSITION`/`REST` + ACKs) | 1.5 s (0.04 %) | 1.4 s |
| Search (720 × `POSITION`, 60 ACKs) | 178 s (4.9 %) | 14 s |
| Charging (2 × `HEARTBEAT` + ACKs) | 0.4 s | 0.5 s |

With two trackers searching at once, the server stays well below 9 %. The core
service warns when more than two trackers are in search mode at the same time.
