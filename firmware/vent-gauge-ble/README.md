# Vent Gauge (BLE, Simos 18)

Firmware for the **Waveshare ESP32-S3-Touch-AMOLED-1.75** (standard, -B or -G GPS version) that
turns it into a wireless vent gauge. It connects over Bluetooth LE to a **Macchina A0** (or AMAleg
clone) running the **esp32-isotp-ble-bridge** firmware, which is the same dongle and firmware
SimosTools uses. It then polls a **Simos 18** ECU with UDS `0x22` requests through the OBD port.

You don't need to wire anything to the car. The A0 stays in the OBD port and the gauge only needs
5 V power.

> **Status: compiles, but untested on a car.** The BLE protocol comes from the bridge source and the
> identifiers come from SimosTools, but nobody has run this build in a vehicle yet. Try it parked
> first, and compare the numbers with SimosTools.

## Screens

Tap the screen to go to the next one. Hold for 1 s to reset peaks; on the G screen, holding re-zeroes the accelerometer.

| # | Screen | Data |
|---|---|---|
| 0 | Boost | MAP − ambient pressure, boost target tick (white), peak tick (amber) |
| 1 | Temps | Oil, coolant, IAT, with warning colours |
| 2 | Timing | Average ignition timing, knock pull per cylinder (1–4) |
| 3 | Lambda | Actual vs. target lambda, AFR |
| 4 | G-force | From the board's QMI8658 accelerometer, with peaks |
| 5 | RPM | RPM, shift light, gear, speed |

A red ring appears on every screen at `SHIFT_RPM`. The screen turns off after `SCREEN_OFF_AFTER_S`
seconds with the engine off or no data, and a tap wakes it.

## Important

* **The A0 accepts one BLE connection at a time.** While the gauge is connected, SimosTools can't
  connect. To flash or log with SimosTools, unplug or switch off the gauge first and wait a few
  seconds.
* **Never run the gauge while flashing the ECU.**
* Identifiers that your ECU's software rejects are disabled automatically on first contact, and the
  serial monitor shows which ones were disabled.
* Power the gauge from **switched** 12 V (an add-a-fuse feeding a 12 V→5 V converter, into the
  header's VBUS and GND, or into USB-C) so it turns off with the car.

## Quick flash (no tools to install)

`release/vent-gauge-ble_full_0x0.bin` is a ready-built image that uses the default settings
(psi, °F, mph, shift light at 6300 rpm).

1. Open https://www.espboards.dev/tools/program/ in Chrome or Edge, and plug in the gauge over USB-C.
2. Connect, choose `vent-gauge-ble_full_0x0.bin`, set the address to **0x0**, and flash.
3. To change any settings, build it yourself as described below.

## Build and flash

1. Install **VS Code** with the **PlatformIO** extension, or run `pip install platformio`.
2. Open this folder (`firmware/vent-gauge-ble`).
3. Edit `src/config.h` for units, gauge ranges, shift RPM and brightness.
4. Plug the gauge into your computer over USB-C, then run **Upload** (`pio run -t upload`).
   If it won't connect: hold **BOOT**, tap **PWR/reset**, release BOOT, then upload again.
5. Open the **Serial Monitor** at 115200 baud to see connection and ECU messages.

Your A0 needs no changes. It keeps running the same bridge firmware for SimosTools.

## How it works

* `src/a0_bridge.cpp` is a BLE client for the bridge. It uses service `0xABF0`, writes to `0xABF1`
  and reads notifications on `0xABF2`. Each message has an 8-byte header
  `F1 flags rxID(7E8) txID(7E0) size`, all little-endian, the same way SimosTools sends it.
* `src/pids.cpp` holds the Simos 18 identifiers and scaling, taken from SimosTools'
  `PIDList22-USA.csv`. Up to 8 identifiers go in each `0x22` request. The fast group (RPM, MAP,
  lambda, timing and more) is polled every other request, and the slow groups (temps, knock, gear,
  etc.) alternate in between.
* `src/main.cpp` handles the display (CO5300 over QSPI, double-buffered canvas), touch (CST9217),
  the IMU, and the screens.

## Credits / licence

The identifier table and scaling are derived from
[SimosTools](https://github.com/Switchleg1/SimosTools) (GPL-3.0). The BLE protocol follows
[esp32-isotp-ble-bridge](https://github.com/Switchleg1/esp32-isotp-ble-bridge). Because of that,
this firmware is released under GPL-3.0.
