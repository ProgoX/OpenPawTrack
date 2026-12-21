# Roadmap

| Milestone | Content | Done when |
|---|---|---|
| **M0 Foundation** | Repo layout, licences, protocol spec, reference codec, test vectors | ✅ spec reviewed; reference codec tests pass |
| **M1 Thin slice** | Tracker (WisBlock): GPS fix every 10 min → encrypted `POSITION` → RAK3172 (stock AT firmware) → bridge → core → SQLite + MQTT → HA `device_tracker` | The cat appears on the HA map. Status: software complete and tested with the simulator; hardware test pending |
| **M2 Battery** | Accelerometer, `REST`, activity counter, adaptive GPS timeout, home detection, `HEARTBEAT`, `STATUS` energy accounting and temperature, shell `energy` | **1-week field test passed** on one charge |
| **M3 Downlink** | Search mode (5 s / 30 min, min. 3 s) with channel sampling, LED command, battery guard, BLE advertising, home detection (from M2), virtual fences, navigate-to-cat view. `ACK` moves to M4, custom receiver firmware only if needed | Search started from HA arrives within ≤ 60 s |
| **M4 Robustness** | Store-and-forward, link state, `BACKLOG`, dedup | Walk out of range and back: no gaps in the track |
| **M5 Hot-swap** | Second tracker, activity intervals, conflict rule, web UI with track history, heatmap, activity/sleep views, export | Swap trackers on the cat: one continuous track |
| **M6 Hardware V1** | Custom PCB (~25 g), pogo pins, double dock, enclosure, collar holder | Cat-ready device, BOM and build guide published |

Hardware purchases: one WisBlock set for M1–M4, a second one before M5.

After M5: sharing (read-only links), anomaly hints refinements, Android PWA with Web Bluetooth close-range search.
