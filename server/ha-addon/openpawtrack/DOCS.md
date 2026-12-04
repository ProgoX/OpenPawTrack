# OpenPawTrack add-on

Receives the LoRa frames of your OpenPawTrack trackers through a RAK3172
receiver on USB, stores positions locally and publishes them to Home Assistant
via MQTT discovery (one `device_tracker` per animal, battery and status sensors
per tracker). The web UI opens from the sidebar.

## Setup

1. Install and start the **Mosquitto broker** add-on (Settings → Add-ons) and
   the MQTT integration. OpenPawTrack finds the broker automatically.
2. Plug in the receiver (RAK3172 breakout + USB-UART adapter).
3. In this add-on's configuration choose the **serial port**, then start it.
4. Open **OpenPawTrack** in the sidebar → **Trackers** → add your tracker with
   its device ID and enter the shown `opt key …` command in the tracker's USB
   console.

No hardware yet? Enable **Simulator** to see a simulated cat.

Full guide: https://github.com/ProgoX/OpenPawTrack/blob/main/docs/getting-started-m1.md
