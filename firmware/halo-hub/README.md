# Halo hub (Simos 18 → Halo gauges, M-Gauge, phone app)

The hub is the only Halo device on the car's CAN bus. It polls a **Simos 18** ECU (VW/Audi MQB) with UDS
`0x22` for the channels the Halo gauges ask for, broadcasts the values over ESP-NOW (protocol v2,
[spec/protocol.md](../../spec/protocol.md)), evaluates alerts and the shift light, keeps stock **M-Gauge**
displays working with MaxxECU frames, and offers the Halo BLE service to the phone app (settings, live data,
firmware updates).

It is built from [mgauge-bridge](../mgauge-bridge) (env `twai`): same board, same wiring, same ISO-TP
driver, same battery-voltage sleep.

> **Status:** both builds compile; the host unit tests pass. Not yet run on hardware. Start with the
> `demo` build at your desk, then try the car while parked.

## Builds

| File in `release/` | Data source | Wiring |
|---|---|---|
| `halo-hub_demo_0x0.bin` | Fake ECU (sweeping values for every channel, still polled through the scheduler) | None |
| `halo-hub_hub_0x0.bin` | OBD port through an SN65HVD230 | See below |

Flash the merged image at address **0x0** (https://www.espboards.dev/tools/program/, or
`pio run -e <env> -t upload`). Board: ESP32-S3-DevKitC-1 **N8R8** (8 MB flash; the image uses the
`default_8MB.csv` partition table with two 3.3 MB OTA slots). Serial monitor: 115200 baud, native USB port.

## Wiring (env `hub`, same as mgauge-bridge `twai`)

```
OBD 16 (+12V) ─[1A fuse]─┬─ buck IN+        buck OUT+ (set to 5.0 V first!) ─ DevKit 5V
                         └─ 100k ─┬─ DevKit GPIO6   (battery sense, for sleep)
                                  ├─ 22k ─ GND
                                  └─ 100nF ─ GND
OBD 4/5 (GND) ─────────── buck IN-          buck OUT- ─ DevKit GND
DevKit 3V3 / GND / GPIO4 / GPIO5 ─ SN65HVD230 3V3 / GND / CTX / CRX
SN65HVD230 CANH ─ OBD 6      SN65HVD230 CANL ─ OBD 14   (120 Ω resistor "121" removed)
```

Pins and sleep thresholds are in `src/config.h`.

## What it does

**Polling (demand-driven).** Every gauge sends `SUBSCRIBE` (channels + rate) every 2 s. The hub polls the
union of the subscriptions received in the last 5 s, plus `rpm` always. Derived channels (`boost`,
`knock_max`, `afr`, …) are expanded to their sources. A channel's wanted rate is the highest rate any
subscriber asked for; rate 0 means the car file's default (`default_rate` in `spec/cars/simos18.yaml`).
Each UDS request carries up to 8 DIDs, the most overdue first (time since last poll × wanted Hz); channels
that are nearly due ride along. One request is in flight at a time, at least 15 ms apart, 400 ms timeout
(NRC `0x78` "response pending" extends it). A rate above what the bus can do (e.g. 255) simply means "as fast
as possible": about 60 requests/s.

* No gauge subscribed: every channel is polled at its default rate × 0.25.
* The hub's own needs are always polled at default rate: the channels of the `alerts` rules, and with M-Gauge
  compatibility on, the 21 channels the MaxxECU frames show.
* The phone app's `LIVE` subscription counts like a gauge until it sends `count 0` or disconnects.
* ECU not answering (car off): one request every 2 s, so the hub doesn't keep the car's network awake.
* NRC `0x31` on a multi-DID request: its DIDs are retried one per request. A DID refused on its own 3 times in
  a row is dropped until the next reboot. NRC `0x13`/`0x14` halves the DIDs per request.

**DATA** goes out as soon as each reply is decoded (no fixed tick), one packet per reply.

**Alerts and shift light** are evaluated in the hub from the `alerts` and `shift` settings and broadcast as
`EVENT ALERT` / `EVENT SHIFT` on every change, then repeated every second while active (ESP-NOW broadcasts
can be lost). A cleared alert is sent 3 times. An `ALERT_ACK` from any gauge (or the app) stops the repeats
until the level rises again. An alert whose channel goes stale (no data for 2 s) is cleared.

* `{"ch":"oil_temp","warn":120,"crit":130}`: level 1 at ≥ 120, 2 at ≥ 130.
* If `crit` < `warn` the rule is a **low** limit: `{"ch":"batt","warn":12,"crit":11.5}`.
* Either limit can be left out. Hysteresis: 1 % of the channel's display range (min 0.1).
* Derived channels work too (`{"ch":"boost","warn":180}`).
* Shift `{"rpm":[5800,6000,6200,6400]}`: level = number of thresholds reached; the last one is always level
  4 (flash). 50 rpm hysteresis.

**HELLO** every 2 s: kind hub, caps CAN, role hub, fw 0.1, battery mV (divider if fitted, else the ECU's
battery channel), name from settings.

## Pairing

* The hub creates a random network id on first boot and keeps it for life (NVS). Packets with another
  network id are ignored.
* **Pairing window:** 60 s after power-up while no gauge is paired, or when the app sends BLE `PAIR` with a
  number of seconds (0 closes it), or when you type `p` on the serial console. While it's open the hub
  broadcasts a `PAIR` offer every second (header network 0, payload network id + seconds left) and the LED
  blinks blue.
* A gauge joins by tapping "Pair with car?"; its `PAIR` join is accepted only while the window is open.
* A gauge that already has the network id (e.g. paired by the app) is added to the paired list when the hub
  hears its `HELLO` or `SUBSCRIBE`. Up to 16 gauges are remembered (`f` on the serial console forgets them).

## M-Gauge compatibility (`mgauge_compat`, default on)

The hub sends the same 20-byte `WEGM` MaxxECU frames as mgauge-bridge every 100 ms (while the ECU answers),
with the same signal mapping (see the mgauge-bridge README for the table and the `canmap.conf` lines for the
user channels).

**Channel:** Halo is fixed on Wi-Fi channel 1, so the WEGM frames go out on **channel 1 only**. mgauge-bridge
repeats every burst on channels 1–13 because an M-Gauge's channel isn't fixed (captures showed 1 on one boot,
5 on another; the 5 was most likely with the gauge's Wi-Fi on). Doing that here would take the radio off
channel 1 for ~40 ms of every 100 ms: Halo gauges would miss packets and DATA would wait. So:

* Set the M-Gauge to ESP-NOW **client**, Wi-Fi **off** (it then stays on channel 1). Check with
  `espnow-sniffer` if in doubt.
* If your M-Gauge really won't sit on channel 1, set `MGAUGE_SWEEP_ALL_CHANNELS 1` in `src/config.h` (the old
  bridge behaviour, at the cost above).

## BLE (phone app)

Name `Halo-Hub-<id>` (e.g. `Halo-Hub-3A41F2`), service `6b1a0001-…`. The service UUID is in the advertising
packet; the name and manufacturer data (`FF FF`, kind 1, network id) are in the scan response (they don't all
fit in 31 bytes).

| Op | Hub behaviour |
|---|---|
| `INFO` | `{"kind":"hub","id":"3A41F2","fw":"0.1.0","board":"esp32-s3-devkitc-1","caps":["can"],"network":"8F21A0C4","role":"hub","name":"Halo Hub","paired":2,"pairing":0}` |
| `GET` / `SET` | keys `name`, `alerts`, `shift`, `mgauge_compat`. Others → status 3. Bad JSON / wrong shape / unknown channel key → status 2. Stored as one JSON document in NVS |
| `LIVE` | as protocol.md; `live` notifications carry the values of each poll reply the app asked for (derived channels arrive as their sources) |
| `OTA_BEGIN` / bulk / `OTA_END` | see below |
| `REBOOT`, `PAIR`, `EVENT` | as protocol.md (`EVENT` is broadcast to the car network and handled locally) |
| `LIST`, `READ`, `WRITE_*`, `DELETE`, `RELAY` | status 1 (the hub has no files) |

## Firmware updates and rollback

`OTA_BEGIN` (size + sha256) opens the next OTA slot (`esp_ota_begin`, sequential erase). Bulk chunks are
`offset u32` + data; the hub writes them in order, hashes them, and notifies `bulk` with the byte count every
16 KB (flow control) and at the end. A chunk with the wrong offset (one was lost) is ignored and the hub
notifies the offset it expects, so the app can resume from there. `OTA_END` checks size and sha256 (status 6
on mismatch), lets `esp_ota_end` validate the image, switches the boot slot, answers, and reboots.
Disconnecting mid-update aborts it.

**Rollback:** the Arduino-ESP32 3.x precompiled bootloader already has `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`
(checked in the framework's sdkconfig), so no custom sdkconfig is needed. The Arduino core would normally mark
a new image valid as soon as it starts; the hub overrides the core's `verifyRollbackLater()` hook so it can
confirm the image itself (`esp_ota_mark_app_valid_cancel_rollback`) after **60 s** of running with ESP-NOW up.
If the new image crashes, hangs (watchdog) or is reset before that, the bootloader boots the previous image
on the next start. While an image is on trial the hub won't deep-sleep (a sleep wake-up is a reset and would
roll back).

## Sleep (env `hub`)

As in mgauge-bridge: with the battery divider fitted, the hub deep-sleeps when the ECU hasn't answered for
60 s and the battery is below 13.0 V; wakes every 15 s to read the voltage without the radio; starts fully
when the engine runs (> 13.2 V) or on CAN traffic. It never sleeps while the app is connected, during an OTA,
or while new firmware is on trial. Without the divider, sleep is skipped. To reflash a sleeping hub: hold
BOOT, tap RST, release BOOT.

## Status LED and serial

| LED (GPIO48 WS2812; set `LED_PIN 38` on v1.1 boards) | Meaning |
|---|---|
| purple, fast blink | firmware update in progress |
| blue, blink | pairing window open |
| red | CAN driver not running / bus-off (env `hub`) |
| amber, short flash every 2 s | ECU not answering |
| green | ECU answering, DATA going out |

Serial prints one status line per second, e.g.

```
ecu=up req=812 rep=812 to=0 nrc=0 drop=0 | gauges=1 paired=1 net=8F21A0C4 ble=0 data=812 wegm=160 | rpm=3250 map=140.2 oil=110.3 lam=0.912 shift=0
```

plus `#` lines for events (pairing, alerts, OTA, settings). Serial commands: `p` open pairing 60 s, `f` forget
paired gauges, `i` print the info JSON.

## Code layout

| Path | What |
|---|---|
| `lib/halo_core/` | Plain C++ (no Arduino): `proto` (packet codec), `scheduler` (poll plan), `alerts` (alerts + shift), `maxx` (WEGM frames), `demo_ecu` (fake ECU) |
| `test/` | Host unit tests for `lib/halo_core`: `test/run_tests.sh` (g++ only) |
| `src/ecu_twai.cpp` | ISO-TP on TWAI (from mgauge-bridge) · `src/ecu_demo.cpp` fake ECU transport |
| `src/radio.cpp`, `src/hub_net.cpp` | ESP-NOW transport · Halo protocol (network id, pairing, HELLO, SUBSCRIBE/EVENT) |
| `src/ble_svc.cpp`, `src/ota.cpp`, `src/settings.cpp` | BLE service · OTA + rollback · settings in NVS |
| `src/power.cpp`, `src/led.cpp`, `src/main.cpp` | Sleep · status LED · glue |

Channel ids, DIDs, conversions, default rates and derived formulas come from `firmware/common/channels_gen.h`
(generated by `tools/gen_channels.py` from `spec/`).

## Build

```
pio run                      # both envs (hub, demo)
test/run_tests.sh            # host unit tests
```

Libraries: NimBLE-Arduino 2.3.2, ArduinoJson 7.4.2 (from GitHub). Platform: pioarduino 55.03.313
(Arduino-ESP32 3.3.x).

## Credits / licence

Identifier table and scaling: [SimosTools](https://github.com/Switchleg1/SimosTools) (GPL-3.0). Released
under GPL-3.0. M-Gauge is a separate product by Mika Pesonen under its own non-commercial licence; this hub
contains no M-Gauge code and only produces data in the format it reads.
