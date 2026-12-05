# ESP-NOW sniffer

This tool captures the wireless packets an **M-Gauge host** broadcasts, so we can work out the
format and build a dongle that feeds Simos 18 data to M-Gauge over ESP-NOW (the same no-wires
mode M-Gauge uses between gauges).

It listens on every WiFi channel and prints each ESP-NOW packet it hears as one line over USB
serial, at 115200 baud:

```
t=12345 ch=1 src=AA:BB:CC:DD:EE:FF dst=FF:FF:FF:FF:FF:FF len=48 data=0102A0...
```

## What you need
* The Waveshare running **M-Gauge 1.1.0**.
* A **second ESP32** to run this sniffer. The best choice is a cheap ESP32 or ESP32-S3 dev board
  (about $5–10), because it can later become the dedicated M-Gauge dongle together with your
  SN65HVD230. A Macchina A0 also works, but flashing this replaces its SimosTools bridge firmware.
  Reflash Switchleg1's `esp32-isotp-ble-bridge` v1.03 release afterwards.

## Steps
1. Flash the sniffer at address **0x0** using https://www.espboards.dev/tools/program/:
   * classic ESP32 or Macchina A0: `release/espnow-sniffer_esp32_0x0.bin`
   * ESP32-S3: `release/espnow-sniffer_esp32s3_0x0.bin`
2. Open a serial monitor at **115200** baud on the sniffer. You can use the PlatformIO or Arduino
   serial monitor, or a browser terminal such as https://serial.huhn.me. You should see
   `# ESP-NOW sniffer ready`.
3. On the M-Gauge Setup page, turn on **WiFi** and **ESP-NOW**, set the ESP-NOW mode to **Host**,
   and turn on **Demo mode**.
4. Once lines start scrolling, let it run for **about 60 seconds**. While it runs, swipe through a
   few M-Gauge screens and note roughly what values the demo shows (RPM, boost and so on).
5. Copy the whole serial output into a text file and send it back, along with your notes.
6. If nothing appears, M-Gauge probably only broadcasts with real CAN data. Say so, and we'll feed
   it test CAN frames instead.
