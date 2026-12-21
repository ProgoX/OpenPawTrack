# OpenPawTrack – Wissensstand

Stand: 21.12.2026. Diese Datei fasst alles zusammen, was in der Entwicklungssitzung
vom 4. bis 21.12.2026 erarbeitet wurde: Ziele, Entscheidungen, Hardware,
Protokoll, Software, Teststand, offene Punkte und die nächsten Schritte.
Ausführliche englische Dokumente: [decisions.md](decisions.md),
[architecture.md](architecture.md), [protocol.md](protocol.md),
[roadmap.md](roadmap.md), [getting-started-m1.md](getting-started-m1.md),
[bom-prototype.md](bom-prototype.md).

Repo: https://github.com/ProgoX/OpenPawTrack (öffentlich, Branch `main`)

---

## 1. Ziel

- Open-Source-GPS-Tracker für Katzen über ein **lokales LoRa-Netz**: ein
  Empfänger zu Hause, ein oder mehrere Tracker an der Katze.
- **Nur Hardwarekosten**: keine Cloud, kein Abo, kein Mobilfunk.
- **Klein und leicht**: Ziel für V1 sind etwa 25 g für den Tracker ohne
  Halsband. Das entspricht dem Gewicht eines Tractive CAT Mini, nur das
  Gewicht diente als Vorbild.
- **Mindestens 1 Woche Akkulaufzeit.**
- **Hot-Swap**: zwei Tracker pro Tier. Einer lädt, der andere hängt an der
  Katze, und der Track am Server bleibt lückenlos.
- Funktionsumfang wie Tractive, soweit er lokal machbar ist (siehe D-25).

## 2. Alle Entscheidungen

| ID | Thema | Entscheidung |
|---|---|---|
| D-01 | Einsatz | Standardmäßig Position alle **10 min**, dazu ein **Suchmodus auf Befehl** |
| D-02 | Funk | **Rohes LoRa P2P** mit eigenem Protokoll (kein LoRaWAN, kein Meshtastic) |
| D-03 | Gewicht | Prototyp aus Dev-Boards, Gewicht egal; **V1 ≈ 25 g** |
| D-04 | Hot-Swap | Aktiv = **lädt nicht UND Bewegung in den letzten 10 min**. Bei mehreren gewinnt der zuletzt bewegte, danach der zuletzt vom Ladegerät genommene |
| D-05 | Bewegungssensor | Ja (LIS3DH, RAK1904): spart GPS in Ruhephasen und entscheidet den Hot-Swap |
| D-06 | Befehlsverzögerung | **Ping-Slots alle 60 s**, Zeit per GPS bzw. ACK synchronisiert |
| D-07 | Suchmodus | Position **alle 5 s** (mindestens 3 s), **endet automatisch nach 30 min**, gesperrt unter ca. 20 % Akku |
| D-08 | Außer Reichweite | **Store-and-Forward** mit Bestätigungen, offen für mehrere Empfänger |
| D-09 | Plattform | **nRF52840 + SX1262**. Prototyp: WisBlock Starter Kit (RAK19007 + RAK4631, 868 MHz) + **RAK12501** (Quectel L76K) + RAK1904 |
| D-10 | Empfänger | **RAK3172** (STM32WLE5) per USB am HA-Rechner, 2 Stück vorhanden |
| D-11 | Funkparameter | **869,525 MHz, SF9, 125 kHz**, ein fester Kanal |
| D-12 | Server | Kerndienst + MQTT + eigene Web-Oberfläche, **Home-Assistant-Add-on** mit MQTT-Discovery |
| D-13 | Fernzugriff | WireGuard oder Tailscale, keine offenen Ports |
| D-14 | Nahbereichssuche | BLE-Advertising im Suchmodus, Suche mit **nRF Connect**; später eine PWA mit Web Bluetooth (nur Android) |
| D-15 | Laden | V1: **magnetische Pogo-Pins + Doppel-Dock**; Prototyp über USB-C |
| D-16 | Sicherheit | **AES-128-CCM**, ein Schlüssel pro Gerät, Übertragung nur per Kabel |
| D-17 | Firmware | **Zephyr** (upstream v4.5); in M1 angepasst, vorher war das nRF Connect SDK geplant |
| D-18 | Strommessung | Feldtest + **Energiebuchhaltung in der Firmware**, PPK2 nur bei Bedarf |
| D-19 | Halsband | **Schnellwechsel-Halter an einem handelsüblichen Sicherheitshalsband** |
| D-20 | Lizenzen | Firmware **Apache-2.0**, Server **AGPL-3.0**, Hardware **CERN-OHL-S-2.0**, Doku **CC BY-SA 4.0** |
| D-21 | Größenordnung | Ein Haushalt, **eindeutige 4-Byte-Geräte-ID** in jedem Paket |
| D-22 | Reihenfolge | M0 → M6, Verschlüsselung ab M1 |
| D-23 | Umweltsensoren | **Temperatur ja** (interner Sensor des nRF52840), **keine Luftfeuchte** |
| D-24 | Web-Oberfläche | **Schlanke Einzelseite** ohne Build-Schritt (Leaflet + OSM), auch als HA-Seitenleiste per Ingress |
| D-25 | Tractive-Funktionen | Heatmap, virtuelle Zäune (sichere Zonen und Sperrzonen, optional mit Auto-Suche), Stromsparen zu Hause (über die Signalstärke statt WLAN), Aktivität und Schlaf, Auffälligkeits-Hinweise, „Zur Katze navigieren“, Teilen, Export (GPX/GeoJSON/CSV), Suchintervall bis 3 s. **Nicht machbar:** weltweite Reichweite, Herz- und Atemfrequenz, öffentliche Bestenliste |
| D-26 | Licht und Ton | **Nur LED** auf Befehl; auf der V1-Platine Platz für einen Summer, aber unbestückt |

Bewusst offen bis M6: GNSS-Modul und Akku für die eigene Platine,
Gehäusematerial und Abdichtung, Antennendesign.

## 3. Hardware

### Einkaufsliste Prototyp (pro Tracker-Satz; der zweite Satz erst vor M5)

| Teil | ca. Preis |
|---|---|
| WisBlock Starter Kit **RAK19007 + RAK4631, 868 MHz** (Bestellcode `RAK4631-8-…`, nicht `-9-`) inkl. LoRa- und BLE-Antenne | 33–45 € |
| **RAK12501** GNSS (Quectel L76K) | ~9 $ RAK-Store / ~16 € Händler |
| **RAK1904** Beschleunigungssensor (LIS3DH) | 3–8 $ |
| LiPo 3,7 V, 250–400 mAh, **JST-PH 2.0**, **Polarität prüfen** | ~6 € |
| USB-C-**Datenkabel**, Kreuzschlitz-Schraubendreher PH0/PH00 | – |

Empfänger: RAK3172-Breakout (vorhanden), USB-UART-Adapter mit **3,3 V**
(CP2102/CH340), 4 Jumperkabel Buchse–Buchse, 868-MHz-Antenne (Groundplane
oder Collinear, möglichst hoch), eventuell ein u.FL-auf-SMA-Adapterkabel.

Warum RAK12501 statt RAK12500: halber Preis, etwas sparsamer. Galileo fehlt,
das spielt in Europa kaum eine Rolle. Ausgegeben wird NMEA (dazu
Quectel-PCAS-Befehle) statt UBX.

### Zusammenbau – wichtig

- **RAK12501 (GPS) in Slot A**: Nur dort liegt UART1.
- **RAK1904 in Slot C oder D**: In Slot A/B kollidiert er mit IO1/IO2 des GPS.
- **Nie ohne LoRa-Antenne senden.** Der Tracker sendet erst, wenn ein
  Schlüssel gesetzt ist.
- Den Akku-Stecker vor dem Einstecken gegen die „+“-Markierung prüfen.
  Billig-LiPos sind oft falsch herum belegt.
- **3V3_S** wird über WB_IO2 geschaltet und versorgt **alle** Sensor-Slots
  gemeinsam. Wird es abgeschaltet, ist auch der Beschleunigungssensor aus
  (betrifft M2).

### Pinbelegung RAK4631 (in `firmware/tracker/boards/rak4631.overlay`)

| Funktion | Pin |
|---|---|
| GNSS-UART (UART1) | TX P0.16, RX P0.15, **9600 Baud** (L76K-Standard) |
| GNSS-Versorgung 3V3_S | WB_IO2 = **P1.02**, aktiv high |
| LED grün (LED1) / blau (LED2) | P1.03 / P1.04 |
| Akkuspannung | AIN3 = P0.05, Teiler 1M/1,5M, Faktor **1,73** (Wert von RAK, noch nicht kalibriert) |
| SX1262 | über das Zephyr-Board `rak4631` (SPI, Alias `lora0`) |

### Flashen

- Den Reset-Knopf **zweimal schnell** drücken, dann erscheint das Laufwerk
  `RAK4631`. Die `.uf2`-Datei draufkopieren.
- Flash-Layout des Adafruit-UF2-Bootloaders: Die App liegt bei **0x26000**,
  Settings-Speicher bei 0xEC000 (32 KB), der Bootloader ab 0xF4000.
- Das funktioniert nur mit `CONFIG_USE_DT_CODE_PARTITION=y`. Ohne diese
  Einstellung landet das Image bei 0x0 und überschreibt den
  Bootloader-Bereich.

## 4. Funk und Protokoll (Kurzfassung von protocol.md)

- **Funkparameter:** 869,525 MHz (Unterband g3: 10 % Duty Cycle, 500 mW
  ERP), SF9, 125 kHz, CR 4/5, explizites Header, CRC an.
  - Präambel: 8 Symbole uplink, 16 downlink.
  - **Sync-Word 0x12** (Registerwert **0x1424**).
  - IQ: normal uplink, **invertiert downlink**.
  - Tracker sendet mit 14 dBm; jeder Sender hält sich selbst an **9 %**
    Sendezeit.
- **Rahmen:** `b0 | device_id u32 | seq u32` (9 Byte Header, Klartext, als
  AAD mitgeprüft), danach `type + body` verschlüsselt, dann **4 Byte MIC**.
  - b0: Version 1 (Bits 7–5), Richtung (Bit 4), Profil (Bits 3–2),
    Reserve (Bits 1–0, müssen 0 sein).
  - Little Endian, höchstens 120 Byte.
- **Verschlüsselung:** AES-128-CCM, M = 4, L = 2.
  - Nonce = `device_id | seq | dir | 00000000` (13 Byte).
  - Getrennte Zähler für uplink und downlink, jeweils streng steigend
    (Schutz gegen Wiederholung).
  - Der Tracker speichert seinen Zähler alle 64 Pakete und macht nach einem
    Neustart mit gespeichertem Wert + 64 weiter.
  - Ein neuer Schlüssel setzt beide Zähler auf 0.
- **Statusbyte:** ACK_REQ, CHARGING, MOVING, SEARCH, FIX_NEW,
  BACKLOG_PENDING, TIME_VALID, HOME.
- **Akku:** `(mV − 2500)/10`. **Temperatur:** `(°C + 40)·2`, 0xFF =
  unbekannt. **Aktivität:** fortlaufender u16-Zähler in 5-s-Einheiten.
- **Nachrichten** (Rahmengröße in Byte, Sendedauer bei SF9):

| Typ | Richtung | Rahmen | Sendedauer |
|---|---|---|---|
| 0x01 POSITION | ↑ | 33 | 247 ms |
| 0x02 REST | ↑ | 20 | 185 ms |
| 0x03 HEARTBEAT (mit Temperatur) | ↑ | 20 | 185 ms |
| 0x04 BACKLOG (1–6 Positionen) | ↑ | 30–95 | bis 534 ms |
| 0x05 STATUS (Energie + Temperatur) | ↑ | 33 | 247 ms |
| 0x06 CMD_ACK | ↑ | 21 | 185 ms |
| 0x81 ACK (+ Befehle) | ↓ | 24+ | 206 ms |
| 0x82 CMD | ↓ | 16+ | – |

- **Befehle:** SEARCH_START, SEARCH_STOP, SET_PARAM, GET_STATUS, REBOOT, LED.
- **Parameter:** NORMAL_INTERVAL_S 600, REST_THRESHOLD_S 600, PING_PERIOD_S
  60, GPS_TIMEOUT_S 45, HEARTBEAT_INTERVAL_S 1800, TX_POWER_DBM 14,
  SEARCH_MIN_BATT_MV 3600, STATUS_INTERVAL_S 21600, SEARCH_BLE 1,
  HOME_RSSI_DBM 0 (aus).
- **Empfangsfenster RX1:** genau 1 s nach dem Ende einer Sendung mit
  ACK_REQ. Das ACK enthält die Serverzeit und dient zur Zeitsynchronisation.
- **Ping-Slots:** Versatz = `1000 + ((id·2654435761) mod 2³²) mod (P·1000−2000)` ms.
- **Store-and-Forward:** Nach 3 fehlenden ACKs gilt die Verbindung als
  verloren. Danach sendet der Tracker gespeicherte Positionen nach, neueste
  zuerst, höchstens 2 BACKLOG-Pakete pro Zyklus.
- **Stromsparen zu Hause:** Ist das ACK so stark wie die Schwelle
  HOME_RSSI_DBM oder stärker, lässt der Tracker das GPS weg und setzt das
  Bit HOME.
- **Serielle Schnittstelle der eigenen Empfänger-Firmware (ab M3):**
  `RX`, `TXAT`, `SYNC` usw. In M1 läuft der RAK3172 mit der
  Original-RUI3-Firmware.
- **Testvektoren:** `docs/test-vectors.json`, erzeugt mit
  `server/core/tools/gen_test_vectors.py`. Firmware und Server müssen sie
  Byte für Byte reproduzieren.

## 5. Software

### Repo-Struktur

```
repository.yaml                 HA-Add-on-Repository
docs/                           Spezifikation, Architektur, Entscheidungen, Anleitung (CC BY-SA)
firmware/                       Apache-2.0
  build.sh                      lokaler/CI-Build (Zephyr v4.5.0, SDK 1.0.1)
  tracker/                      Zephyr-App für rak4631
  tests/host/                   Host-Tests (Codec, AES-CCM, NMEA) gegen die Testvektoren
receiver/                       Empfänger-Firmware (ab M3)
server/                         AGPL-3.0
  core/openpawtrack/            Python-Paket
  ha-addon/openpawtrack/        Home-Assistant-Add-on
hardware/                       CERN-OHL-S (ab M6)
.github/workflows/              server-tests, firmware (Host-Tests + UF2-Artefakt)
```

### Tracker-Firmware (M1)

- Ablauf: alle 10 min GPS an, Fix holen (beim allerersten Mal bis 120 s,
  danach 45 s), GPS aus, POSITION verschlüsselt senden.
- Ohne Fix wird die letzte bekannte Position ohne FIX_NEW gesendet.
- In M1 ist MOVING immer gesetzt, die Aktivität ist 0, und CHARGING wird
  noch nicht ausgewertet.
- **LEDs:** blau an = GPS sucht, grüner Blitz = gesendet, blaues Blinken
  alle 30 s = kein Schlüssel.
- **Konsolenbefehle (USB):** `opt id | key <32hex> | status | gps | send |
  interval <s> | gpstimeout <s> | txpower <dBm> | reboot`.
- **Settings:** `opt/key`, `opt/seq`, `opt/params` per NVS.
- **Geräte-ID:** die unteren 32 Bit von FICR.DEVICEID.
- **Größe:** etwa 120 KB Flash, 31 KB RAM.
- **Dateien:** `proto.c`/`aes128.c` (ohne Zephyr-Abhängigkeit), `nmea.c`,
  `gnss.c`, `radio.c`, `store.c`, `battery.c`, `shell_cmds.c`, `main.c`.

### Server (Python, `server/core/openpawtrack`)

| Modul | Aufgabe |
|---|---|
| `protocol.py` | Referenz-Codec |
| `receiver.py` | RAK3172 mit RUI3-AT-Befehlen (`+EVT:RXP2P:RSSI:SNR:HEX`, auch das alte zweizeilige Format) + Simulator (Katze „Simba“) |
| `core.py` | entschlüsseln, Wiederholungen abwehren, speichern, Zustand von Tier und Tracker |
| `hotswap.py` | Auswahl des aktiven Trackers |
| `db.py` | SQLite (`animal`, `device`, `device_status`, `uplink`, `fix`, `activity`), Dateirechte 0600 |
| `mqtt.py` | MQTT + HA-Discovery |
| `web.py`, `static/` | Oberfläche + JSON-API, Leaflet ist mitgeliefert |
| `ha_addon.py` | Einstiegspunkt im Add-on |
| `cli.py` | `openpawtrack run`, `device add/list/remove` |

- **RUI3-Startbefehle:** `AT`, `AT+NWM=0`, `AT+PRECV=0`,
  `AT+PFREQ=869525000`, `AT+PSF=9`, `AT+PBW=125`, `AT+PCR=0`, `AT+PPL=8`,
  `AT+PTP=14`, `AT+SYNCWORD=1424`, `AT+IQINVER=0`, `AT+PRECV=65534`.
  Über die Add-on-Option `rui3_init` lassen sie sich ersetzen.
- **MQTT-Topics:** `openpawtrack/status` (online/offline),
  `openpawtrack/animal/<slug>/state`, `openpawtrack/device/<id>/state`.
- **HA-Entitäten:**
  - pro Tier: `device_tracker`, „Active tracker“, „Last fix“
  - pro Tracker: Akku %, Spannung, Temperatur, Signalstärke, zuletzt
    gesehen, Laden
- **Web-API:**
  - `GET api/state`, `GET api/track?animal_id=&hours=`
  - `POST api/devices` gibt den Schlüssel **genau einmal** zurück
  - `DELETE api/devices/<id>`
  - Kein GET gibt je einen Schlüssel heraus. Statische Dateien sind gegen
    Path-Traversal geschützt.
- **Add-on** (aktuelle Version 0.1.1):
  - nur aarch64/amd64
  - Basis-Image steht direkt im Dockerfile (`FROM python:3.12-alpine`);
    `build.yaml` ist entfernt
  - installiert das Paket per `pip` direkt aus dem GitHub-Repo; `ARG
    BUILD_VERSION` sorgt dafür, dass ein Update neuen Code holt.
    **Bei jeder Server-Änderung die Version in `config.yaml` erhöhen**, sonst
    baut der Supervisor nicht neu.
  - Ingress auf Port 8099, nur von der Ingress-IP **172.30.32.2** erreichbar
  - MQTT-Zugang kommt automatisch über die Supervisor-API
    (`services: mqtt:want`)
  - Optionen: `serial_port`, `simulate`, `log_level`, `rui3_init`
- **Ohne HA starten:**
  `openpawtrack -c config.json run` mit `{"serial_port":"sim","mqtt":{"enabled":false}}`.
  Die Oberfläche ist dann unter http://localhost:8099/ erreichbar.

## 6. Energiebudget (Schätzung, noch nicht gemessen)

| Posten | mAh/Tag |
|---|---|
| GPS (72 Versuche, 8 s bei 20 mA, 10 % Timeouts) | ~4,5 |
| LoRa TX (144 × 0,25 s × 45 mA) | 0,45 |
| RX1 + Ping-Slots | ~0,08 |
| Schlaf + Beschleunigungssensor (~15 µA) | 0,36 |
| **Summe normaler Tag** | **~5,4** |
| Eine Suche à 30 min | ~12 |

Mit 250 mAh (davon etwa 200 nutzbar) reicht das für etwa 5 Wochen ohne
Suchen oder 1 Woche mit etwa 13 Suchen. **Das gilt erst ab M2**: In M1 gibt
es keine Ruhe-Erkennung, also nur wenige Tage Laufzeit.

## 7. Was geprüft ist

- Die C-Verschlüsselung der Firmware erzeugt **Byte für Byte** dieselben
  Pakete wie die Python-Referenz (14 Testvektoren). Jede
  Ein-Bit-Manipulation wird abgewiesen.
- Die Host-Tests laufen mit AddressSanitizer und UBSan.
- Den NMEA-Parser decken Host-Tests ab, Nord/Süd/Ost/West und Prüfsumme
  eingeschlossen.
- **59 Server-Tests** sind grün, lokal und in GitHub Actions:
  - Kern, Hot-Swap und Wiederholungsschutz
  - Web-API und IP-Sperre
  - Add-on-Konfiguration
  - RUI3-Empfänger mit einem nachgespielten RAK3172 über eine virtuelle
    serielle Schnittstelle (pty)
- MQTT und HA-Discovery sind mit einem echten Mosquitto-Broker getestet.
- Die Oberfläche ist mit Playwright-Screenshots geprüft, auf Deutsch und
  Englisch.
- Der Firmware-Build läuft mit frischer Zephyr-Installation und in CI. Das
  UF2-Image beginnt bei 0x26000 mit der Family 0xADA52840.
- Im Zephyr-Treiber nachgesehen: Aus Sync-Word 0x12 wird der Registerwert
  0x1424, passend zu `AT+SYNCWORD=1424`.

## 8. Hardware-Stand (21.12.2026)

- Der Tracker ist zusammengebaut, die Firmware M1 ist geflasht und läuft.
- `opt status`: device id **`74b7bddc`**, Schlüssel fehlt noch, seq 0,
  battery 4368 mV. Der Akku war **nicht angesteckt**, gemessen wurde also
  der Ladeausgang am USB, und der Wert ist plausibel.
- GPS und Funk sind auf echter Hardware noch **unbestätigt**, weil der
  Tracker erst mit Schlüssel einen Zyklus startet.
- Home Assistant läuft auf einem **Raspberry Pi**. Das Add-on wurde
  inzwischen in einer lokalen Desktop-Sitzung installiert und gebaut; dabei
  entstanden die Fixes für Add-on 0.1.1 (Basis-Image, Kartenkacheln).
- Der Empfänger ist laut letztem Stand noch nicht verdrahtet bzw. nicht
  bestätigt.

## 9. Offene Punkte und Risiken

- **Die Syntax der RUI3-AT-Befehle** ist nicht auf Hardware geprüft
  (`AT+PBW=125` oder Index? Format von `AT+SYNCWORD`?). Im Add-on-Log auf
  `ERROR` achten und notfalls `rui3_init` anpassen.
- **Akkufaktor 1,73** ist nicht kalibriert. Mit angestecktem Akku gegen ein
  Multimeter prüfen.
- Mit abgeschaltetem 3V3_S können die UART-Leitungen das L76K über die
  Signalpins teilweise mit Strom versorgen. In M2 prüfen und die Pins dann
  auf hochohmig schalten.
- Ohne Ersatzversorgung für den GNSS-Speicher (V_BCKP) gibt es eventuell
  jedes Mal einen Kaltstart, also lange Fix-Zeiten. Das wird in M2 geprüft
  (Standby des L76K statt Abschalten).
- In welcher Reihenfolge das L76K seine Sätze schickt, ist unbekannt. Die
  Firmware wertet beim RMC aus, ein Versatz von 1 s ist unkritisch.
- Log und Shell schreiben gleichzeitig auf die USB-Konsole, dadurch
  erscheinen Zeilen doppelt. Rein kosmetisch, wird in M2 behoben.
- Ein Ausbruchsalarm über die virtuellen Zäune kommt im Normalbetrieb
  **bis zu 10 min verzögert**.
- Das Add-on läuft nur auf aarch64/amd64 und nicht auf 32-Bit-HA.
- Den RUI3-Empfänger in M1 hört nur auf einem Kanal mit einem SF. Für das
  zeitgesteuerte Senden ab M3 braucht er eine eigene Firmware (Zephyr hat
  das Board `rak3172`).
- Ein HA-MCP in der Desktop-App ist von der Cloud-Sitzung aus nicht
  erreichbar. Der offizielle HA-MCP verwaltet vermutlich keine Add-ons.

## 10. Nächste Schritte

1. ~~Add-on-Repository hinzufügen und Add-on installieren~~ (erledigt in der
   lokalen Sitzung). Ein-Klick-Link für spätere Installationen:
   https://my.home-assistant.io/redirect/supervisor_add_addon_repository/?repository_url=https%3A%2F%2Fgithub.com%2FProgoX%2FOpenPawTrack
2. Prüfen, dass Mosquitto und die MQTT-Integration eingerichtet sind.
3. Den **RAK3172 verdrahten**: 3V3↔3V3, GND↔GND, TX↔RX, RX↔TX. Den Adapter
   auf 3,3 V stellen und an den Pi stecken, die Antenne möglichst hoch.
4. Im Add-on den seriellen Port (`/dev/serial/by-id/…`)
   wählen, starten und **das Log mit den AT-Antworten prüfen**.
5. In der Oberfläche den Tracker **`74b7bddc`** anlegen und den Befehl
   `opt key …` in die Tracker-Konsole eingeben. Der Schlüssel wird nur
   einmal angezeigt und gehört in keine Notiz.
6. Den Tracker ans Fenster oder nach draußen bringen und auf
   `device 74b7bddc seq 0 POSITION` im Log warten. Danach erscheint die
   Katze auf der Karte.
7. Dann folgt **M2**:
   - Bewegungssensor, REST-Pakete und Aktivitätszähler
   - adaptives GPS-Timeout und GNSS-Standby
   - Erkennung des Ladezustands, HEARTBEAT mit Temperatur
   - STATUS mit Energiebuchhaltung, Stromsparen zu Hause
   - **1-Wochen-Feldtest**

## 11. Meilensteine

| | Inhalt | Status |
|---|---|---|
| M0 | Fundament, Spezifikation, Referenz-Codec | ✅ |
| M1 | Durchstich: GPS → LoRa → HA-Karte | Software ✅, Hardware-Test läuft |
| M2 | Akku: Bewegung, Ruhe, adaptives GPS, Energie, Feldtest | offen |
| M3 | Downlink: eigene Empfänger-Firmware, ACK, Ping-Slots, Suchmodus, BLE, LED, Zäune, Navigation | offen |
| M4 | Store-and-Forward | offen |
| M5 | Hot-Swap mit 2 Trackern, Verlauf, Heatmap, Aktivität, Export | offen |
| M6 | Eigene Platine (~25 g), Pogo-Pins, Doppel-Dock, Gehäuse, Halter | offen |

## 12. Entwicklungsumgebung und Stolpersteine

- Zephyr **v4.5.0**, Zephyr-SDK **1.0.1**. Die Toolchain muss unter
  `<sdk>/gnu/arm-zephyr-eabi` liegen, sonst findet CMake keine Architektur.
- Benötigte west-Module: `cmsis*`, `hal_nordic`, `segger`, `picolibc`,
  **`loramac-node`**. Letzteres braucht man auch mit dem nativen
  LoRa-Treiber, weil die Kconfig für SX126x dort liegt.
- `west init --clone-opt=--depth=1 … --mr v4.5.0` funktioniert.
- LoRa: `CONFIG_LORA_MODULE_BACKEND_NATIVE=y`. Nur dieses Backend
  unterstützt `sync_word` in `lora_modem_config`.
- In Zephyr 4.5 gibt `uart_irq_update()` **void** zurück.
- `boards/rak4631.overlay` ersetzt die MCUboot-Partitionen durch
  `nordic/nrf52840_partition_uf2_sdv6.dtsi`. `boards/rak4631.conf` setzt
  `CONFIG_USE_DT_CODE_PARTITION=y`.
- Die USB-Konsole (CDC-ACM) bringt das Board automatisch mit.
- Leaflet ist mitgeliefert (BSD-2), damit die Oberfläche ohne CDN
  funktioniert, auch hinter Ingress.
- `web/` als Paketordner kollidierte mit `web.py`; die statischen Dateien
  liegen deshalb in `static/`.
- Der Supervisor baut ohne `build.yaml` bzw. mit seinem Standard-Basis-Image
  ohne `pip`; daher steht das Basis-Image fest im Dockerfile.
- Home Assistant sendet `Referrer-Policy: no-referrer`, OpenStreetMap blockiert
  Kachel-Anfragen ohne Referrer. Die Oberfläche setzt deshalb für die Kacheln
  eine eigene Referrer-Policy.

## 13. Quellen

- RAK-Store, RAK12501: https://store.rakwireless.com/products/wisblock-rak12501-gnss-module
- RAK12501-Datenblatt: https://docs.rakwireless.com/product-categories/wisblock/rak12501/datasheet/
- RAK19003-Datenblatt: https://docs.rakwireless.com/product-categories/wisblock/rak19003/datasheet/
- RUI3-AT-Handbuch: https://docs.rakwireless.com/RUI3/Serial-Operating-Modes/AT-Command-Manual/
- RAK-Forum zu WB_IO2/3V3_S: https://forum.rakwireless.com/t/confused-about-pin-definition-in-variant-h-power-management/7575
- RAK-Forum zu IO1/IO2 in Slot A: https://forum.rakwireless.com/t/can-t-use-wb-io1-and-wb-io2-pins-on-rak4631-with-rak19007/14979
- Meshtastic WisBlock Base Boards: https://meshtastic.org/docs/hardware/devices/rak-wireless/wisblock/base-board/
- Tractive Katzen-Tracker: https://tractive.com/en-us/pd/gps-tracker-cat
- Zephyr, Board RAK4631: https://docs.zephyrproject.org/latest/boards/rakwireless/rak4631/doc/index.html
