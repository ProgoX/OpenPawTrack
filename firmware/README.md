# Firmware

| Folder | Content |
|---|---|
| `tracker/` | Tracker firmware (Zephyr RTOS, board `rak4631`) |
| `tests/host/` | Host unit tests of the protocol codec, AES-CCM and NMEA parser, checked against `docs/test-vectors.json` |

## Tracker

Every 10 minutes while the cat moves: GPS fix (RAK12501 / Quectel L76K) →
encrypted `POSITION` frame (AES-128-CCM) → LoRa 869.525 MHz SF9. After 10
minutes without motion a short `REST` frame replaces the GPS fix until the cat
moves again. Without open sky, GPS attempts become shorter and rarer. On
USB power there is no GPS, only a `HEARTBEAT` every 30 minutes. Key,
frame counter and parameters are kept in flash. A USB console provides `opt id |
key | status | motion | rest | energy | usb | search | gps | send | interval | gpstimeout |
txpower | reboot`. `opt usb ignore` acts as on battery, for tests at the desk.

| File | Job |
|---|---|
| `src/proto.c`, `src/aes128.c` | frame codec + AES-128-CCM (no Zephyr dependency) |
| `src/nmea.c` | NMEA RMC/GGA parser (no Zephyr dependency) |
| `src/gnss.c` | GNSS power and UART, fix acquisition |
| `src/radio.c` | SX1262 transmit, 9 % duty-cycle guard, listening for commands |
| `src/cmd.c` | commands from the server (no Zephyr dependency) |
| `src/store.c` | key, counter, parameters (Zephyr settings/NVS) |
| `src/motion.c` | accelerometer (LIS3DH) interrupt |
| `src/activity.c` | activity counter and rest detection (no Zephyr dependency) |
| `src/gps_policy.c` | when to use GPS and when to give up (no Zephyr dependency) |
| `src/energy.c` | energy accounting for `STATUS` (no Zephyr dependency) |
| `src/temperature.c` | die temperature |
| `src/usb_power.c` | USB only while a cable is plugged in |
| `src/battery.c` | battery voltage (AIN3) |
| `src/shell_cmds.c` | console commands |
| `src/main.c` | main loop |
| `boards/rak4631.overlay` | UF2 flash layout (app at 0x26000), GNSS UART/power, LEDs |

Build: `./build.sh` (Linux x86_64; it sets up Zephyr v4.5.0 and SDK 1.0.1 in
`.zephyr-ws/` on first run). CI builds the `.uf2` on every push (Actions →
firmware → artifact). Flashing: double-press reset, then copy `zephyr.uf2`
onto the `RAK4631` drive. Details:
[docs/getting-started-m1.md](../docs/getting-started-m1.md).

Host tests: `make -C tests/host`.

Note: the firmware uses upstream Zephyr rather than the nRF Connect SDK
(decision D-17, amended). It is lighter to set up and has everything M1–M3
need. Switching later is possible because the code only uses Zephyr APIs.

License: Apache-2.0
