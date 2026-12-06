# M-Gauge bridge (Simos 18 → ESP-NOW)

This firmware lets **stock M-Gauge** (1.1.0, from Mr-Mika/M-Gauge) show live data from a **Simos 18** ECU
(VW/Audi MQB, e.g. A3 8V, Golf 7 GTI/R) with no wiring to the gauge.

An ESP32-S3 dev board polls the ECU with UDS `0x22`, the same way SimosTools does. It packs the values into
**MaxxECU default CAN v1.3** frames, the layout M-Gauge's stock `canmap.conf` expects, and broadcasts them
over **ESP-NOW** in the same packet format an M-Gauge "ESP-NOW host" uses. Set the gauge to ESP-NOW **client**
and it shows the data.

> **Status: all three builds compile, but none is tested yet.** The packet format comes from a real
> capture of an M-Gauge 1.1.0 host, and the ECU identifiers come from SimosTools. Start with the `demo`
> build to check the radio link, then try the car while parked.

## Pick a build

| File in `release/` | Data source | Wiring |
|---|---|---|
| `mgauge-bridge_demo_0x0.bin` | Fake sweeping values | None. Use it to test the link at your desk |
| `mgauge-bridge_twai_0x0.bin` | OBD port through an SN65HVD230 | 3V3, GND, CTX→**GPIO4**, CRX→**GPIO5**, CANH→OBD pin 6, CANL→OBD pin 14, OBD pin 16 (12 V) → 5 V buck → 5V/GND |
| `mgauge-bridge_a0_ble_0x0.bin` | Macchina A0 over Bluetooth | None. Only power the board. SimosTools can't connect to the A0 while this runs |

`twai` leaves the A0 free for SimosTools. For a self-contained dongle with sleep, see
[OBD dongle](#obd-dongle-env-twai) below. Remove the 120 Ω jumper on the SN65HVD230 module, because the
car's bus is already terminated.

Flash at address **0x0** (https://www.espboards.dev/tools/program/, or `pio run -e <env> -t upload`).
The serial monitor (115200, native USB port) prints a status line every second.

## OBD dongle (env `twai`)

```
OBD 16 (+12V) ─[1A fuse]─┬─ buck IN+        buck OUT+ (set to 5.0 V first!) ─ DevKit 5V
                         └─ 100k ─┬─ DevKit GPIO6   (battery sense, for sleep)
                                  ├─ 22k ─ GND
                                  └─ 100nF ─ GND
OBD 4/5 (GND) ─────────── buck IN-          buck OUT- ─ DevKit GND
DevKit 3V3 / GND / GPIO4 / GPIO5 ─ SN65HVD230 3V3 / GND / CTX / CRX
SN65HVD230 CANH ─ OBD 6      SN65HVD230 CANL ─ OBD 14   (120 Ω resistor "121" removed)
```

**Sleep.** OBD pin 16 stays live with the car off, and an awake DevKit draws about 0.1 A. With the
battery divider fitted, the dongle deep-sleeps when the ECU has not answered for 60 s and the
battery is below 13.0 V. It wakes every 15 s, reads the voltage without starting the radio, and
starts fully once the engine runs (alternator above 13.2 V), or straight away on CAN traffic.
With only the ignition on (engine off) it stays asleep. While the ECU isn't answering, it sends
one request every 2 s instead of continuously. Without the divider, sleep is skipped automatically.

Sleep current depends on the board: the DevKit's power LED, USB chip and regulator, plus the buck
converter, usually add up to a few mA (about 0.1 Ah a day). Remove the power LED to save more.

To reflash a sleeping dongle, hold **BOOT**, tap **RST**, release BOOT, then flash.

## Gauge settings (Waveshare running M-Gauge)

| Setting | Value |
|---|---|
| Enable ESP-Now | On |
| ESP-NOW Mode | **Client** |
| ESP-NOW MAC filter | Off |
| Demo mode | Off |
| Enable WiFi | Off. With WiFi on, the gauge sent no ESP-NOW at all. Turn it on only to use the web config, then off again |

Swipe up or down on a gauge screen to save, then power-cycle the gauge.

M-Gauge has no channel setting, and its channel changes: one capture showed channel 1, another channel 5.
So by default (`ESPNOW_CHANNEL 0` in `src/config.h`) the bridge repeats every burst on channels 1–13,
about 10 times a second each. If the `espnow-sniffer` always shows the same channel for your gauge, set
`ESPNOW_CHANNEL` to it for a faster update rate.

## What shows up where

| M-Gauge signal (stock canmap) | Simos 18 source |
|---|---|
| RPM | Engine speed (F40C) |
| Throttle position | Accelerator pedal % (1070) |
| MAP | Manifold absolute pressure, kPa (39C0) |
| Lambda avg / Lambda A | Measured lambda (10C0) |
| Lambda Tgt | Lambda setpoint (F444) |
| Ign timing | Average ignition timing (2004) |
| Vehicle speed | Vehicle speed (2033) |
| Knock corr / Knock cyl | Largest knock pull of cylinders 1–4 (200A–200D) and its cylinder |
| Battery | Battery voltage (14A6) |
| Baro Pressure | Ambient pressure (13CA) |
| Inlet air temp | IAT (1001) |
| Coolant temp | Coolant (F405) |
| Oil Temp | Oil temperature (202F) |
| Gear | Current gear (210F) |
| Boost Solenoid | Wastegate position % (39A2) |
| Boost Target | MAP setpoint, kPa absolute (39C1) |
| User Chan 1 | Turbo speed, krpm (1040) |
| User Chan 2 | Engine torque, Nm (437C) |

The bridge also sends frame **0x5F0** (knock pull per cylinder, signed, deg x100). M-Gauge ignores it; the `dash-gauge` firmware uses it.

To give the user channels proper names, open the M-Gauge web config, edit `canmap.conf`, and replace the
`SIGNAL:65` and `SIGNAL:66` lines with:

```
SIGNAL:65,id=0x538,startBit=0,bitLength=16,endian=little,signed=0,factor=1,offset=0,scaling=10,min=0,max=200,alarmLimitMin=0,alarmLimit=200,alarmSource=0,name=krpm|Turbo speed
SIGNAL:66,id=0x538,startBit=16,bitLength=16,endian=little,signed=1,factor=1,offset=0,scaling=10,min=0,max=500,alarmLimitMin=0,alarmLimit=500,alarmSource=0,name=Nm|Engine torque
```

M-Gauge's MAP and Boost Target are absolute pressures, as on a MaxxECU.

## M-Gauge ESP-NOW packet format

Worked out from a capture of M-Gauge 1.1.0 in host mode. Each CAN frame is one broadcast packet of 20 bytes:

| Bytes | Content |
|---|---|
| 0–3 | `57 45 47 4D` ("WEGM") |
| 4–5 | `01 01` (constant in every captured packet) |
| 6–7 | CAN DLC, uint16 little-endian (`08 00`, or `06 00` for 0x526) |
| 8–11 | CAN ID, uint32 little-endian (`20 05 00 00` = 0x520) |
| 12–19 | CAN data, padded with zeros to 8 bytes |

The host sends one burst of every frame (0x520–0x528, 0x530–0x542) about every 100 ms on the Wi-Fi channel
it is on. Event frames (0x526 / 0x542) are also sent as soon as they change.

## Build

PlatformIO, `board = esp32-s3-devkitc-1`. Run `pio run -e demo|twai|a0_ble`. Settings are in `src/config.h`.

## Credits / licence

Identifier table and scaling: [SimosTools](https://github.com/Switchleg1/SimosTools) (GPL-3.0). A0 BLE
protocol: [esp32-isotp-ble-bridge](https://github.com/Switchleg1/esp32-isotp-ble-bridge). Released under
GPL-3.0. M-Gauge is a separate product by Mika Pesonen under its own non-commercial licence. This bridge
contains no M-Gauge code and only produces data in the format it reads.
