# Architecture

This document describes how the components behave. The radio format is in
[protocol.md](protocol.md), and the reasons behind each choice are in
[decisions.md](decisions.md).

## 1. Components

```
 ┌──────────── on the cat ────────────┐       ┌──────────────── at home (Home Assistant host) ─────────────────┐
 │ Tracker A (nRF52840 + SX1262)      │       │                                                                │
 │  GNSS · accelerometer · LiPo · BLE │ LoRa  │  Receiver (RAK3172) ─USB─► receiver bridge ─┐                  │
 │ Tracker B (in the double dock)     │◄────► │                                             │ MQTT (Mosquitto) │
 └────────────────────────────────────┘       │  Receiver 2 (optional, another place) ──────┤                  │
                                              │                                             ▼                  │
                                              │                     core service (HA add-on)                   │
                                              │                     · decrypt, replay check                    │
                                              │                     · device and animal state, hot-swap        │
                                              │                     · downlink scheduler (ACK, ping slots)     │
                                              │                     · SQLite                                   │
                                              │                     · web UI                                   │
                                              │                     · HA MQTT discovery ──► Home Assistant     │
                                              └────────────────────────────────────────────────────────────────┘
                           remote access: WireGuard / Tailscale (no open ports)
```

| Component | Folder | Language | License |
|---|---|---|---|
| Tracker firmware | `firmware/` | C, Zephyr / nRF Connect SDK | Apache-2.0 |
| Receiver firmware | `receiver/` | C (RUI3 custom app or Zephyr) | Apache-2.0 |
| Receiver bridge, core service, web UI, HA add-on | `server/` | Python 3 | AGPL-3.0 |
| PCB, enclosure, dock, holder | `hardware/` | KiCad, FreeCAD/STEP | CERN-OHL-S-2.0 |
| Documentation | `docs/` | Markdown | CC BY-SA 4.0 |

## 2. Tracker

### 2.1 State machine

```
              VBUS on                                   VBUS off
   ┌───────────────────────────► CHARGING ─────────────────────────────┐
   │                          heartbeat 30 min                         ▼
   │                          GPS off, RX1 only                     ACTIVE ◄──────────┐
   │                                                       GPS fix every 10 min       │ motion
   │                                                       ping slots on              │ interrupt
   │                                                                │                 │
   │                                       no motion for 10 min     ▼                 │
   │                                                             RESTING ─────────────┘
   │                                                       REST frame every 10 min,
   │                                                       no GPS, ping slots on
   │
   │   SEARCH_START (from ACTIVE or RESTING, battery ≥ SEARCH_MIN_BATT_MV)
   │   ───────────────► SEARCH: GPS continuous, POSITION every 5 s, BLE advertising
   │                    ends after duration, SEARCH_STOP or low battery → ACTIVE / RESTING
   └── VBUS on in any state → CHARGING
```

- **Waking from RESTING:** the motion interrupt starts a new cycle
  immediately. The cat left its sleeping place, and that is the interesting
  moment.
- **Charging below 0 °C is blocked.** The firmware reads the nRF52840
  temperature sensor while VBUS is present and disables the charger below
  0 °C and above 45 °C (`charge` = fault). On the WisBlock prototype the
  charger cannot be switched off from firmware, so there it only reports. The
  V1 PCB gets a charger with an enable pin.
- **Accelerometer:** LIS3DH on the RAK1904, in low-power mode at 10 Hz with a
  motion-threshold interrupt. Roughly 2–6 µA.

### 2.2 Adaptive GPS timeout

Indoors, a GPS attempt nearly always ends in a timeout, and timeouts are the
largest energy cost.

Two rules shorten and thin out the attempts:

- **Give up early.** After 20 s the tracker looks at the satellite signals
  (GSV). With fewer than 3 satellites of at least 25 dB-Hz there is no open sky,
  and the attempt ends. Otherwise it may use the full `GPS_TIMEOUT_S` (45 s;
  120 s until the first fix after boot).
- **Try less often.** After 3 consecutive failures ("probably indoors") only
  every 3rd cycle uses GPS; the others send `POSITION` without `FIX_NEW`. The
  counter resets on a successful fix, and on waking from RESTING (the cat may
  have gone outside).

A plain 20 s timeout after failures would not work: the L76K needs about 30 s
for a fix after its supply was off, so a cat that leaves the house would stay
"indoors" until its next rest.

To be investigated in M2: keeping the GNSS backup supply (V_BCKP) on for warm
starts, the validity of ephemeris after long rests, and L76K standby versus
switching the 3V3_S rail off completely.

### 2.3 Energy budget (estimate, before measurement)

Assumes about 50 % of the day RESTING, L76K GNSS (~18–21 mA tracking), 14 dBm TX.

| Item | Assumption | mAh/day |
|---|---|---|
| GPS (72 attempts, 8 s avg at 20 mA + 10 % timeouts) | | ~4.5 |
| LoRa TX (144 frames × 0.25 s × 45 mA) | | 0.45 |
| LoRa RX1 (144 × 0.1 s × 6 mA) | | 0.02 |
| Ping slots (1440 × 25 ms × 6 mA) | | 0.06 |
| Sleep plus accelerometer (~15 µA) | | 0.36 |
| **Total normal day** | | **~5.4** |
| One 30-min search | GPS 20 mA + TX + BLE | ~12 |

A 250 mAh LiPo (~80 % usable) gives 200 mAh. That covers **~5 weeks without
searches, or one week with ~13 searches**. The 1-week target therefore has a
good margin. The firmware's energy accounting (`STATUS`, shell `energy`)
checks this estimate in the field test.

### 2.4 Firmware structure (Zephyr)

```
firmware/
  app/
    src/
      main.c            state machine
      radio.c           SX1262 via Zephyr LoRa driver, duty-cycle accounting
      proto.c           frame codec + AES-CCM (PSA crypto, CC310 hardware)
      gnss.c            Quectel L76K driver (NMEA + PCAS commands), adaptive timeout
      motion.c          LIS3DH interrupt handling
      timesync.c        RTC, GPS/ACK sync, ping-slot scheduling
      backlog.c         ring buffer in flash (ZMS/NVS)
      energy.c          per-component on-time accounting
      ble.c             search-mode advertising
      shell_cmds.c      status, gps, radio, key, energy, param
    boards/             rak4631 + rak19007 shield overlay; later the openpawtrack_v1 board
    prj.conf
  tests/                ztest unit tests (proto.c against docs/test-vectors.json)
```

Delivery: CI builds a `.uf2` that is flashed by drag-and-drop onto the RAK4631
bootloader drive (double-tap reset).

## 3. Receiver

- M1: stock RUI3 AT firmware in P2P receive mode (`AT+PRECV=65534`), with
  frequency, SF, bandwidth, CR, preamble and sync word set via AT commands.
  Receive only.
- From M3/M4: custom firmware implementing the serial interface in
  protocol.md §9, with precise timed TX (`TXAT`).

## 4. Server

### 4.1 Processes

- **receiver bridge**, one per receiver: serial ↔ MQTT. It publishes raw frames
  and executes timed TX requests. It holds no keys.
- **core service:** subscribes to raw frames, decrypts them, checks replays,
  updates state, schedules downlinks, stores to SQLite, publishes state, and
  serves the web UI.

The bridge and the core MAY run in one process when there is a single local
receiver, which is the default in the HA add-on.

### 4.2 MQTT topics

| Topic | Payload | Direction |
|---|---|---|
| `openpawtrack/rx/<receiver_id>` | `{"t_utc_ms", "t_us", "rssi", "snr", "hex"}` | bridge → core |
| `openpawtrack/tx/<receiver_id>` | `{"id", "t_us" or "t_utc_ms", "hex"}` | core → bridge |
| `openpawtrack/txresult/<receiver_id>` | `{"id", "ok", "reason"}` | bridge → core |
| `openpawtrack/animal/<animal>/state` | position, active device, stale, conflict | core → HA |
| `openpawtrack/device/<device_id>/state` | battery, charging, mode, link, RSSI, last seen | core → HA |
| `openpawtrack/animal/<animal>/search/set` | `ON` / `OFF` | HA → core |
| `homeassistant/.../config` | MQTT discovery | core → HA |

Home Assistant entities per animal: `device_tracker` (GPS with accuracy), a
search-mode `switch`, and sensors for active tracker and last fix. Per device:
battery, charging state, temperature, RSSI and link state.

### 4.3 Data model (SQLite)

```
animal        (id, name)
device        (device_id PK, animal_id FK, key BLOB, ul_seq, dl_seq, name)
fix           (device_id, fix_time, lat_e7, lon_e7, hacc_m, source[live|backlog|search],
               attributed_animal_id NULL, received_at, PRIMARY KEY(device_id, fix_time))
uplink        (id, device_id, seq, type, state, batt_mv, rssi, snr, receiver_id, received_at)
device_status (device_id PK, charging, moving, mode, last_motion_at, last_unplugged_at,
               last_seen_at, link)
command       (id, device_id, payload, status[queued|sent|acked|failed], dl_seq, tries, created_at)
```

### 4.4 Hot-swap: which tracker is on the cat?

Evaluated for each animal after every uplink:

1. **Candidates** are the devices of this animal that are *not charging* and
   were *seen within the last 30 min*.
2. No candidates: the animal has no active tracker. Its position stays the last
   known one, marked `stale`.
3. One candidate: it is active.
4. Several candidates: the one with the **most recent motion** wins
   (`MOVING` set or `FIX_NEW` in a `POSITION`). On a tie, the one **most
   recently unplugged** wins. The animal gets the attribute `conflict: true`.

The animal's track consists of fixes from the device that was active at the
time of the fix. The core keeps activity intervals per device, so backlog fixes
that arrive later are attributed correctly. Fixes from inactive devices are
stored with `attributed_animal_id = NULL` and are not shown on the animal's
map.

### 4.5 Downlink scheduler

- RX1: on each uplink with `ACK_REQ`, build an `ACK` (plus queued commands, if
  they fit) and send `tx` with `t_us = rx_end + 1 s` to the receiver that heard
  the frame best (highest SNR within 50 ms when there are several receivers).
- Ping slot: for each device with queued commands and no RX1 expected before
  the slot, send `CMD` at the slot's UTC time.
- Track per-receiver duty cycle and refuse to go over 9 %.

### 4.6 Web UI (decision D-24)

A single page served by the core service: plain HTML/JS, Leaflet with
OpenStreetMap tiles, no build step, mobile-first. It is reachable directly or
through Home Assistant ingress (add-on panel in the sidebar).

| Area | Content | Milestone |
|---|---|---|
| Map | latest position with accuracy circle | M1 |
| Search | search button, live positions every 5 s, countdown to auto-stop | M3 |
| Diagnostics | energy accounting, GPS success rate, raw frames, RSSI/SNR per receiver | M3 |
| Devices | add tracker, generate key, assign to animal, parameters | M1 (minimal) → M3 |
| Status | battery, temperature, charging, active tracker (hot-swap), last seen | M2 → M5 |
| Track history | day/range view, points coloured by age | M5 |
| Heatmap | where the cat spends its time, by period | M5 |
| Virtual fences | draw safe and no-go zones; alerts via HA; optional auto-start of search mode on escape | M3 |
| Navigate to cat | in search mode: own phone position (browser geolocation), distance and bearing to the cat | M3 |
| Activity and sleep | active minutes per day, rest phases, 14-day baseline, "more/less active than usual" hints | M2 (data) → M5 (views) |
| Home detection | calibration helper for `HOME_RSSI_DBM` | M2 |
| LED | "light up" button (slow, fast, steady) | M3 |
| Export | GPX, GeoJSON, CSV | M5 |
| Sharing | HA users; read-only share links with expiry for pet sitters | after M5 |

Home Assistant gets entities and notifications (MQTT discovery). The UI is the
tool for everything about trackers and animals.

### 4.7 Derived features (server-side)

- **Virtual fences:** polygons per animal, typed `safe` or `no_go`. They are
  evaluated on every fix of the active device. An escape (leaving every safe
  zone, or entering a no-go zone) raises an MQTT event for HA. If enabled, it
  queues `SEARCH_START`. Latency in normal mode: up to one cycle (10 min).
- **Activity:** per-uplink deltas of the activity counter (protocol §5.6) are
  summed per hour and day. Sleep is the sum of rest phases (`REST` frames
  plus the `rest_min` field).
- **Anomaly hints:** today's active minutes compared with the 14-day median.
  A hint is raised when today deviates by more than ±50 % (configurable).

## 5. Security and privacy

- Keys exist only in the tracker's flash and the core's SQLite database (file
  mode 0600, inside the HA add-on's data volume).
- No cloud and no open ports. Remote access goes through WireGuard or
  Tailscale.
- The receiver and bridge see only ciphertext.

## 6. Physical design (target V1)

- About 25 g including battery and enclosure, comparable in weight to
  commercial cat trackers.
- Magnetic pogo pins (charge plus SWD/UART) with a 3D-printed **double dock**.
- A slim holder stays on any **breakaway safety collar**; the tracker snaps in
  or out in seconds, and both trackers fit the same holder.
- A finder label on the enclosure.
