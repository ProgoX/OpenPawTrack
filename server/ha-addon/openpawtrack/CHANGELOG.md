# Changelog

## 0.6.0
- **Locate now**: a button per animal in Home Assistant and in the web UI
  fetches one fresh position, also while the tracker rests. The add-on starts
  a short search and stops it at the first new fix; without GPS reception it
  ends after about 3 minutes. New sensor "Locate status". No new tracker
  firmware needed.

## 0.5.1
- After a Home Assistant restart the add-on waits up to 5 minutes for the MQTT
  broker. Before, it could start first and then ran without MQTT: no sensor
  updates and the search switch did nothing.

## 0.5.0
- The tracker temperature comes with every report (needs tracker firmware 0.8);
  before, it came only every 6 hours on battery.
- New sensor "Temperature measured" shows when the temperature was taken.

## 0.4.0
- **Search mode** (needs tracker firmware 0.7): a switch per animal in Home
  Assistant and a button in the web UI. The tracker then sends its position
  every 5 seconds for 30 minutes. Starting takes up to a minute.

## 0.3.0
- The add-on asks the receiver every 5 minutes whether it still answers. New
  sensor "Receiver ... Problem"; the receiver is set up again when it is back.
- Frames that arrive while the receiver is being set up are no longer lost.

## 0.2.0
- New per animal: last motion, mode (active, resting, charging) and active
  minutes today.
- New per tracker: GPS satellites and time to fix, firmware version,
  estimated consumption and time on battery (needs tracker firmware 0.6).
- The web UI shows mode, last motion and active minutes.

## 0.1.1
- Fix the web UI map: OpenStreetMap tiles were blocked inside Home Assistant.

## 0.1.0
- First version (milestone M1): RUI3 receiver, decryption, SQLite storage,
  MQTT discovery, web UI with map and tracker management, simulator.
