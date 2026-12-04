# Prototype bill of materials (M1–M5)

Prices are approximate (Dec 2026, excl. shipping, and partly excl. VAT). Check
before ordering.

## Tracker (one set; a second set is needed from M5)

| Qty | Part | Purpose | approx. price |
|---|---|---|---|
| 1 | **WisBlock Starter Kit: RAK19007 base + RAK4631 core, 868 MHz** | carrier (USB-C, LiPo charger, 4 sensor slots) + nRF52840/SX1262, including LoRa and BLE antennas | 33–45 € |
| 1 | **RAK12501** WisBlock GNSS (Quectel L76K) | GPS, any sensor slot | ~9 $ (RAK store), ~16 € at resellers |
| 1 | **RAK1904** WisBlock Accelerometer (LIS3DH) | motion detection, another sensor slot | 3–8 $ |
| 1 | LiPo 3.7 V, **250–400 mAh**, **JST-PH 2.0** plug, **check polarity before plugging in** | battery | ~6 € |

Notes:
- Select the **868 MHz** variant of the RAK4631 (order code `RAK4631-8-…`;
  `-9-` is 915 MHz).
- The RAK12501 usually ships with its GNSS antenna. If not, buy a passive
  GNSS patch antenna with an IPEX/u.FL connector.
- The "Meshtastic Starter Kit" variants also work. Their firmware is simply
  overwritten.
- Alternative carrier: the RAK19003 Mini Base (30 × 35 mm, 2 sensor slots) is
  smaller than the RAK19007 (30 × 60 mm). For the prototype, size does not
  matter (decision D-03).

## Receiver

| Qty | Part | Purpose | approx. price |
|---|---|---|---|
| 1 | RAK3172 breakout board (already available) | LoRa receiver | – |
| 1 | USB-UART adapter, **3.3 V logic** (CP2102 / CH340) | connection to the HA host | ~5 € |
| 4 | Jumper wires, female–female (Dupont) | 3V3, GND, TX→RX, RX→TX (crossed) | ~2 € |
| 1 | 868 MHz antenna (ground plane or collinear, placed as high as possible), plus a u.FL→SMA pigtail if needed | range | 10–30 € |

Use the UART that the RUI3 AT interface listens on (see the breakout's pinout).
Never feed 5 V to the 3V3 pin.

The antenna and its height matter more for range than anything on the tracker.

## Tools

- A USB-C **data** cable (included with the RAK store kit)
- A small Phillips screwdriver (PH0/PH00) for the WisBlock screws
- Optional, later: Nordic Power Profiler Kit II (decision D-18)
