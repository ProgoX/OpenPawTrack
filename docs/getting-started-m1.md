# Getting started: milestone M1

At the end of this guide, your tracker sends its GPS position every 10 minutes
and your cat appears on the Home Assistant map and in the OpenPawTrack web UI.

M1 is the "thin slice": positions only. The tracker does not yet save power
(accelerometer, rest detection), so expect only a few days of battery life
for now. That comes in M2.

## 1. Assemble the tracker

1. Plug the **RAK4631** core into the core slot of the **RAK19007** base board.
2. Plug the **RAK12501 GNSS** module into **sensor slot A**. It needs the UART
   that only slot A provides.
3. The **RAK1904** accelerometer goes into **slot C or D** (not A or B: it
   would clash with the GPS pins). M1 does not use it yet.
4. Fix the modules with the small screws.
5. Connect the antennas:
   - the **LoRa antenna** to the RAK4631 connector marked LORA.
     **Never transmit without an antenna**: it can damage the radio.
   - the GNSS antenna to the RAK12501. The ceramic side faces the sky.
   - the BLE antenna is not needed yet.
6. Battery: check the polarity of the JST-PH plug against the `+` mark on the
   base board before plugging it in. Many cheap LiPos are wired the other way
   round.

## 2. Flash the firmware

1. Get `zephyr.uf2`:
   - from GitHub: **Actions → firmware → latest run → Artifacts →
     openpawtrack-tracker-rak4631** (you need to be logged in), or
   - build it yourself on Linux: `firmware/build.sh`.
2. Connect the RAK4631 to your computer with a USB-C **data** cable.
3. **Double-press the reset button** on the base board quickly. A USB drive
   named `RAK4631` (or similar) appears.
4. Copy `zephyr.uf2` onto the drive. The board reboots by itself and the drive
   disappears.

## 3. Open the tracker console

The tracker shows up as a USB serial port.

- Windows: PuTTY or the Arduino IDE serial monitor (COM port).
- macOS/Linux: `screen /dev/ttyACM0 115200` (macOS: `/dev/cu.usbmodem…`).
- Chrome/Edge without installing anything:
  [Serial Terminal](https://googlechromelabs.github.io/serial-terminal/).

Press Enter. You get the prompt `uart:~$`. Type:

```
opt id
```

Note the 8-character **device ID**, for example `1a2b3c4d`. `opt status`
shows everything at a glance, and `opt help` lists all commands.

## 4. Wire the receiver

RAK3172 breakout ↔ USB-UART adapter (set the adapter to **3.3 V**):

| RAK3172 breakout | USB-UART adapter |
|---|---|
| 3V3 | 3V3 |
| GND | GND |
| TX (the AT-command UART, usually UART2) | RX |
| RX | TX |

Then:
- connect the 868 MHz antenna, placed as high as possible
- plug the adapter into the Home Assistant host

The RAK3172 must run RAK's **RUI3** firmware, which is the factory default
on current modules. To check, send `AT+VER=?` in a terminal at 115200 baud.

## 5. Install the Home Assistant add-on

1. **Settings → Add-ons → Add-on Store → ⋮ → Repositories**, then add
   `https://github.com/ProgoX/OpenPawTrack`.
2. Install the **Mosquitto broker** add-on (if not already there), start it,
   and make sure the **MQTT** integration is set up.
3. Install **OpenPawTrack**. On the **Configuration** tab, pick the serial
   port of the USB-UART adapter. Start the add-on.
4. Open **OpenPawTrack** from the sidebar.

No hardware yet? Enable **Simulator** in the configuration to see a simulated
cat called "Simba".

## 6. Register the tracker

1. In the web UI go to **Trackers → Add tracker**. Enter the device ID from
   step 3, a name (e.g. `Minka A`) and the animal (e.g. `Minka`).
2. The UI shows a command like `opt key 91b7d1f7…`. **Copy it into the
   tracker console** and press Enter. The key is shown only once. If you lose
   it, add the tracker again to get a new key.
3. The tracker immediately starts its first cycle. The blue LED shows GPS
   searching, the green flash shows a transmission.
4. Take the tracker outside or to a window. The first GPS fix after power-up
   can take up to 2 minutes.

Within a few seconds of the green flash:
- the add-on log shows `device 1a2b3c4d seq 0 POSITION …`
- the cat appears on the map
- Home Assistant shows a new device tracker `device_tracker.openpawtrack_minka`
  and the tracker's sensors

## Troubleshooting

| Symptom | Check |
|---|---|
| Add-on log shows `AT+… -> ERROR` warnings at start | Your RUI3 version may use other command names. Look up the exact syntax for `AT+PFREQ`, `AT+PSF`, `AT+PBW`, `AT+SYNCWORD` in RAK's AT manual for your version and enter a corrected list under **RUI3 init commands**. Then send me the log. |
| No frames at all | Is the tracker's LoRa antenna connected? Does `opt status` show uplinks without errors? Is the receiver at most a few hundred metres away for the first test? |
| `frame from unknown device` | The device ID in the web UI does not match `opt id`. |
| `authentication failed` | The key in the tracker does not match. Add the tracker again and enter the new `opt key …`. |
| `replayed/stale seq` | The tracker was re-keyed with an old key. Add it again. |
| `no fix within … s` | GPS needs open sky; indoors it usually fails. `opt gpstimeout 120` gives it more time. |
| Battery shows a wrong value | The RAK4631 battery divider factor may need calibration. Tell me the value from `opt status` and the voltage measured with a multimeter. |

Useful console commands: `opt send` (run a cycle now), `opt interval 60` (send
every minute for testing; set it back with `opt interval 600`), `opt gps`.

Sending me logs: copy the add-on log (**Log** tab) and the tracker console
output.
