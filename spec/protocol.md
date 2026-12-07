# Protocol v2

All multi-byte numbers are **little-endian**. Floats are IEEE-754 float32.

## 1. ESP-NOW (hub ↔ gauges)

Broadcast to FF:FF:FF:FF:FF:FF on Wi-Fi channel **1** (fixed; the hub moves everyone with `CHANNEL` if
the user changes it). Max 250 bytes per packet.

### Header (12 bytes)

| Off | Size | Field |
|---|---|---|
| 0 | 2 | magic `'H','L'` |
| 2 | 1 | version = 2 |
| 3 | 1 | type (below) |
| 4 | 4 | network id (0 = not paired; only `HELLO`/`PAIR` may use 0) |
| 8 | 3 | sender device id (MAC bytes 3..5) |
| 11 | 1 | sequence (per sender, wraps) |

### Types

| Type | Name | From | Payload |
|---|---|---|---|
| 0x01 | `DATA` | hub, leader | `count u8`, then `count` × (`channel u16`, `value f32`). NaN = not available. Max 39 values. |
| 0x02 | `HELLO` | all, every 2 s | `kind u8` (1 hub, 2 gauge), `caps u8` (bit0 GPS, bit1 SD, bit2 IMU, bit3 CAN, bit4 BLE-A0 client), `role u8` (0 none, 1 hub, 2 leader, 3 follower), `fw u16` (major<<8 \| minor), `battery_mv u16`, `name` (16 bytes, zero padded) |
| 0x03 | `SUBSCRIBE` | gauges, on screen change and every 2 s | `rate_hz u8` wanted for all, `count u8`, `count` × `channel u16` |
| 0x04 | `EVENT` | any | `event u8`, `arg` (see below) |
| 0x05 | `GPS` | leader, every fix | `lat f64`, `lon f64`, `speed_kmh f32`, `course f32`, `sats u8`, `fix u8`, `tod_ms u32` (UTC ms of day) |
| 0x06 | `FILE` | leader → one device | `target id[3]`, `transfer u8`, `offset u32`, `total u32`, `path_len u8`, `path`, data (rest). Receiver replies `ACK`. Only paths under `/cfg/` are accepted. |
| 0x07 | `ACK` | any | `target id[3]`, `transfer u8`, `offset u32` = next byte expected, `status u8` (0 ok, 1 bad offset, 2 storage full, 3 error) |
| 0x08 | `PAIR` | hub (offer) / gauge (join) | offer: `new network id u32`, `expires_s u8`. join: `network id u32` |
| 0x09 | `CHANNEL` | hub | `wifi_channel u8`, `switch_in_ms u16` |

### Events

| Event | Arg | Meaning |
|---|---|---|
| 1 `PAGE` | `group u8`, `page u8` | Linked gauges in `group` go to page index `page` |
| 2 `ALERT` | `channel u16`, `level u8` (0 clear, 1 warn, 2 critical) | A limit was crossed. Every gauge shows it until cleared or tapped |
| 3 `ALERT_ACK` | `channel u16` | Someone tapped the alert; all gauges hide it |
| 4 `SHIFT` | `level u8` (0 off … 4 flash) | Shift light stage, so all gauges flash together |
| 5 `MARK` | – | User marked a moment (logged as a bookmark) |
| 6 `PERF` | `run u8`, `time_ms u32`, `trap_kmh10 u16` | A performance result |
| 7 `LAP` | `lap u16`, `time_ms u32`, `best u8` | A lap was completed |

### Rules

- Values are only valid for 2 s after the packet; after that gauges show `--`.
- Hub polls the union of all `SUBSCRIBE` lists received in the last 5 s (always including `rpm`, so it can tell
  if the engine is running). If no gauge subscribes, it polls the default set at a low rate.
- `DATA` is sent as soon as a poll response arrives (no fixed 100 ms tick), so latency is ECU latency + ~2 ms.
- The hub keeps sending MaxxECU frames (`WEGM` packets, see firmware/mgauge-bridge) when "M-Gauge
  compatibility" is on, so stock M-Gauges keep working alongside Halo gauges.

## 2. BLE (phone ↔ device)

Every Halo device advertises the service below with the local name `Halo-<kind>-<id hex>`
(e.g. `Halo-Gauge-3A41F2`). Manufacturer data: `0xFFFF` (test id, replace when registered) + `kind u8` + `network id u32`,
so the app can group devices by car before connecting.

Service UUID `6b1a0001-2b5e-4a46-9d1c-1f5d4c8a0000`

| Characteristic | UUID suffix | Props | Use |
|---|---|---|---|
| `info` | `…0002…` → `6b1a0002-2b5e-4a46-9d1c-1f5d4c8a0000` | read | JSON: `{"kind":"gauge","id":"3A41F2","fw":"0.3.0","board":"ws-amoled-175","caps":["gps","sd","imu"],"network":"8F21A0C4","role":"leader","name":"Left pillar"}` |
| `live` | `6b1a0003-…` | notify | Same payload as an ESP-NOW `DATA` packet minus the header (count + pairs). Only sent while subscribed. |
| `cmd` | `6b1a0004-…` | write, notify | Request/response, framing below |
| `bulk` | `6b1a0005-…` | write without response, notify | File / firmware data chunks |

The app requests MTU 517 and 2M PHY. Chunk size = MTU − 3 − 8.

### `cmd` framing

Request: `op u8`, `req u8` (app-chosen id), payload. Response (notify): `op | 0x80`, `req`, `status u8`
(0 ok, 1 unknown op, 2 bad args, 3 not found, 4 busy, 5 io error, 6 verify failed), payload.

| Op | Name | Request payload | Response payload |
|---|---|---|---|
| 0x01 | `INFO` | – | same JSON as `info` |
| 0x02 | `LIST` | path (utf-8) | JSON array `[{"n":"log_0003.csv","s":123456,"t":1765000000}]` |
| 0x03 | `READ` | `offset u32`, `length u32`, path | data follows on `bulk` as `offset u32` + bytes; then response with `crc32 u32` of the range |
| 0x04 | `WRITE_BEGIN` | `size u32`, `crc32 u32`, path | – |
| 0x05 | `WRITE_END` | – | – (status 6 if crc mismatch; file only replaced on success) |
| 0x06 | `DELETE` | path | – |
| 0x07 | `GET` | key (utf-8) | value JSON |
| 0x08 | `SET` | `key\0value-json` | – |
| 0x09 | `LIVE` | `rate_hz u8`, `count u8`, `count` × `channel u16` (count 0 = stop) | – |
| 0x0A | `OTA_BEGIN` | `size u32`, `sha256[32]` | – |
| 0x0B | `OTA_END` | – | – (status 6 if hash mismatch; device reboots into new image after the response) |
| 0x0C | `REBOOT` | – | – |
| 0x0D | `RELAY` | `target id[3]`, then a `WRITE_BEGIN` payload | Leader forwards the next file over ESP-NOW `FILE` to `target` |
| 0x0E | `PAIR` | `seconds u8` | – (hub opens pairing) |
| 0x0F | `EVENT` | ESP-NOW event payload | – (sent to the car network, e.g. clear peaks, mark) |

Writes: after `WRITE_BEGIN` / `OTA_BEGIN` the app streams `bulk` writes of `offset u32` + bytes.
The device notifies `bulk` with `offset u32` every 16 KB as flow control; the app keeps at most 32 KB in flight.

### Settings keys (`GET`/`SET`)

| Key | Type | Device |
|---|---|---|
| `name` | string | all |
| `units` | `{"pressure":"psi"\|"bar"\|"kpa","temp":"f"\|"c","speed":"mph"\|"kmh"}` | gauge |
| `screens` | array of layout file paths in page order | gauge |
| `link_group` | 0 = independent, 1–8 = pages follow other gauges in that group | gauge |
| `brightness` | number 0–255 | gauge |
| `auto_dim` | bool | gauge |
| `alerts` | `[{"ch":"oil_temp","warn":120,"crit":130}]` (channel base units). A low limit (e.g. battery) is written with `crit` < `warn`; `"below": true` may be added for clarity. Give both limits for a low limit (the hub infers direction from their order) | all, hub evaluates |
| `shift` | `{"rpm":[5800,6000,6200,6400]}` | hub |
| `log` | `{"hz":20,"auto":true,"pre_s":10}` | leader |
| `mgauge_compat` | bool | hub |
| `role` | `"auto"\|"leader"\|"follower"` | gauge |

## 3. Files on a gauge (LittleFS `/cfg`, SD `/logs`)

| Path | Content |
|---|---|
| `/cfg/settings.json` | All settings above |
| `/cfg/screens/<name>.json` | Layouts, see layout.md |
| `/logs/log_NNNN.csv` | Datalog (SD), one per drive |
| `/logs/perf.csv`, `/logs/laps.csv` | Results (SD) |
| `/cfg/tracks.json` | Saved start/finish lines |

### Log CSV

First line: `# halo-log v1 car=simos18 device=3A41F2 fw=0.3.0`
Second line: column headers `time_s,utc,lat,lon,gps_kmh,...,<channel key>[unit],...,mark`.
Base units in the file (kPa, °C, km/h). Compatible with Datazap / MegaLogViewer CSV import.
