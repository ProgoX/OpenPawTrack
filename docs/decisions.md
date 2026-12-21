# Design decisions

These decisions were made at the project's start (December 2026). Each one
gives the choice and the short reason. If you want to change one, open an issue
that names the decision ID.

| ID | Topic | Decision | Why |
|---|---|---|---|
| D-01 | Use case | Logging every 10 min by default, plus a **search mode on command** | GPS dominates energy use. Live tracking all the time would mean recharging daily. |
| D-02 | Radio stack | **Raw LoRa point-to-point** with its own protocol (no LoRaWAN, no Meshtastic) | Local only, hardware costs only. A single receiver for about €20 instead of a LoRaWAN gateway. Full control over windows and hot-swap. |
| D-03 | Weight | Prototype from dev boards (weight not important). **V1 ≈ 25 g** | Comparable in weight to commercial cat trackers. |
| D-04 | Hot-swap | Two trackers per animal. Active = **not charging AND motion within the last 10 min**. Ties go to the most recently moved, then the most recently unplugged. | A tracker left lying on a table must not "become" the cat. |
| D-05 | Accelerometer | Yes (LIS3DH) | Skips GPS while the cat rests and drives the hot-swap decision. |
| D-06 | Command latency | **Channel sampling every 9 s** plus a 10 s preamble (amended in M3 from "ping slots every 60 s") | A command arrives within ~10 s, for ~0.9 mAh/day. No common clock and no custom receiver firmware needed. |
| D-07 | Search mode | **Position every 5 s, auto-stop after 30 min**, rejected below ~20 % battery | ~10 mAh per search. Keeps the tracker findable. |
| D-08 | Out of range | **Store-and-forward** with acknowledgements; architecture open to several receivers | No gaps when the cat roams beyond range. |
| D-09 | Tracker platform | **nRF52840 + SX1262**. Prototype: WisBlock Starter Kit (RAK19007 + RAK4631 868 MHz) + **RAK12501 GNSS (Quectel L76K)** + RAK1904 | Bluetooth LE for close-range search, mature low-power ecosystem. The L76K costs half as much as the u-blox RAK12500 and draws a little less power. Missing Galileo matters little in Europe. |
| D-10 | Receiver | **RAK3172** (STM32WLE5) over USB at the Home Assistant host | Two are already available. Cheap. |
| D-11 | Radio parameters | **869.525 MHz, SF9, 125 kHz**, one fixed channel | A single-channel receiver can hear only one SF. The g3 sub-band allows 10 % duty cycle and 500 mW. |
| D-12 | Server | Core service + MQTT + own web UI, **Home Assistant add-on** with MQTT discovery | HA is already running. Users without HA still get a standalone service. |
| D-13 | Remote access | WireGuard / Tailscale | No open ports, no cloud. |
| D-14 | Close-range search | BLE advertising in search mode, located with **nRF Connect** (V1). An Android PWA with Web Bluetooth comes later. | No app-store costs, no app project for V1. |
| D-15 | Charging | **Magnetic pogo pins + double dock** (V1). USB-C on the prototype. | Waterproof, light, makes swapping trackers quick. |
| D-16 | Security | **AES-128-CCM**, one key per device, wired provisioning only | Prevents eavesdropping on positions and battery-draining fake commands. |
| D-17 | Firmware | **Zephyr** (upstream v4.5; amended in M1 from "nRF Connect SDK", which is lighter to set up for CI and contributors and can be adopted later) | Power management, precise timers, BLE and crypto from one source. UF2 drag-and-drop flashing. |
| D-18 | Power measurement | Field test plus **energy accounting in the firmware**. A PPK2 only if needed. | No extra purchase up front. |
| D-19 | Collar | **Quick-release holder on any breakaway safety collar** | The safety release comes from a proven commercial product. Swapping takes seconds. |
| D-20 | Licensing | Firmware **Apache-2.0**, server **AGPL-3.0**, hardware **CERN-OHL-S-2.0**, docs **CC BY-SA 4.0** | Firmware stays compatible with Zephyr. Server and hardware stay open. |
| D-21 | Scale | One household. **Unique 4-byte device ID** in every frame. | Neighbours running their own OpenPawTrack on the same channel do not interfere. |
| D-22 | Order | M0 → M6 (see roadmap). Crypto from M1 on. | A thin end-to-end slice first, so no unencrypted protocol variant ever exists. |
| D-23 | Environment sensors | **Temperature yes** (nRF52840 internal sensor, in `HEARTBEAT`/`STATUS`). **No humidity sensor.** | Temperature is free and explains cold-weather battery drops and blocks charging below 0 °C. A humidity sensor needs an opening in the waterproof enclosure and would mostly measure the fur microclimate. |
| D-24 | Own web UI | **Lean single-page UI** served by the core service (no build step, Leaflet + OpenStreetMap, mobile-first), also shown as an HA add-on panel (ingress). Can grow into a PWA later. | Low maintenance, easy for contributors. A PWA comes only when Web Bluetooth close-range search is needed. |
| D-25 | Feature parity | Every Tractive feature that works locally is in scope: **heatmap, virtual fences (safe and no-go zones, optional auto-search), home power saving (ACK RSSI instead of Wi-Fi), activity and sleep tracking, anomaly hints, navigate to the cat, sharing (HA users, read-only links), GPX/GeoJSON/CSV export, search interval down to 3 s**. Out of scope: worldwide cellular range, heart and respiratory rate, a public leaderboard. | Matches the commercial benchmark without a cloud or subscription. |
| D-26 | Light / sound | **LED only**, switched on by command (ping slot). Footprint for a buzzer on the V1 PCB, not populated. | Close range is covered by BLE. A sound could scare a frightened cat away. |

Open, to be decided in M6: the GNSS module and battery for the custom PCB, the
enclosure material and sealing, and the antenna design.
