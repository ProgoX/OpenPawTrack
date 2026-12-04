# OpenPawTrack

**An open-source GPS tracker for cats that uses your own local LoRa network.
No subscription, no cloud. You pay only for the hardware.**

> Status: **M1, thin slice.** Tracker firmware, receiver bridge, core service,
> web UI and Home Assistant add-on are written and tested in software; the
> first hardware test is pending. Start here:
> [getting started](docs/getting-started-m1.md). See also the [roadmap](docs/roadmap.md).

## Goals

- **~25 g** on the collar (V1), with **≥ 1 week** of battery life
- A position every **10 min**; a **search mode** on demand with a position every **5 s**
- **Two trackers per cat**, so one charges while the other is worn (hot-swap)
- **Local only**: one receiver at home (RAK3172) plus a **Home Assistant** add-on
- **Close-range search** over Bluetooth LE for the last few metres
- **End-to-end encrypted** (AES-128-CCM, one key per device)

## How it works

```
cat ── tracker (nRF52840 + SX1262 + GNSS + accelerometer)
          │  LoRa 869.525 MHz, SF9
          ▼
home ── receiver (RAK3172) ─USB─► core service ─MQTT─► Home Assistant (map, alerts, search button)
```

## Repository layout

| Folder | Content | License |
|---|---|---|
| [`docs/`](docs) | [protocol](docs/protocol.md), [architecture](docs/architecture.md), [decisions](docs/decisions.md), [prototype BOM](docs/bom-prototype.md) | CC BY-SA 4.0 |
| [`firmware/`](firmware) | tracker firmware (Zephyr / nRF Connect SDK) | Apache-2.0 |
| [`receiver/`](receiver) | receiver firmware (RAK3172) | Apache-2.0 |
| [`server/`](server) | core service, receiver bridge, web UI, HA add-on | AGPL-3.0 |
| [`hardware/`](hardware) | PCB, enclosure, dock, collar holder | CERN-OHL-S-2.0 |

See [LICENSING.md](LICENSING.md) for details.

## Safety

Only attach the tracker to a **breakaway safety collar**. A cat that gets caught
must be able to free itself.

## Legal

The tracker transmits in the EU 868 MHz SRD band (869.4–869.65 MHz, 10 % duty
cycle, ≤ 500 mW ERP). Check the rules that apply where you live before
transmitting.
