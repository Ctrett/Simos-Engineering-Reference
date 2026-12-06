# Architecture

```
                 ┌──────────────── car ────────────────┐
  OBD port ──CAN── HUB (ESP32-S3 + CAN transceiver)      │
                 │   polls ECU, owns the car network     │
                 │        │ ESP-NOW "Halo v2" (2.4 GHz)  │
                 │   ┌────┴─────┬───────────┐            │
                 │ GAUGE 1    GAUGE 2     GAUGE 3        │
                 │ (leader:   (follower)  (follower)     │
                 │  GPS, SD)                             │
                 └────┬──────────────────────────────────┘
                      │ BLE
                  PHONE APP (Android, later iOS)
```

## Devices

| Device | Hardware today | Job |
|---|---|---|
| **Hub** | ESP32-S3 DevKit + SN65HVD230 (later: own PCB in an OBD shell) | Only device on the CAN bus. Polls the ECU for the channels the gauges ask for, broadcasts values. Sleeps with the car. Also speaks MaxxECU frames so a stock M-Gauge still works. |
| **Gauge** | Waveshare ESP32-S3-Touch-AMOLED-1.75(-G) | Draws screens from layout files. If it has GPS + microSD it can be the **leader**: logs, times runs, shares GPS with the others. |
| **Phone app** | Flutter (one codebase for Android and iOS) | Set up the car network, edit layouts, live view, download and view logs, run history, firmware updates. |

The hub can also be a Macchina A0 (BLE, polled by the leader gauge) for people who don't want to build a dongle.
In that mode the leader gauge does the hub's job and re-broadcasts values to the other gauges.

## Car network

- Every device has a **device id** (lower 3 bytes of its MAC) and belongs to one **network id** (random 32-bit,
  created by the hub, or by the leader in A0 mode).
- Packets with another network id are ignored. Two Halo cars parked next to each other don't mix.
- **Pairing:** the hub opens pairing for 60 s after power-up with no paired gauges, or when the app asks.
  A new gauge shows "Pair with car?" and joins with a tap. The app can also pair devices.
- Roles: the gauge with GPS + SD becomes leader on its own (lowest device id wins a tie). The app can override.

## What makes multiple gauges worth it

- **Demand-driven polling.** Each gauge tells the hub which channels its current screen needs. The hub
  polls only the union, so a single boost gauge updates far faster than if everything were polled.
- **One shift light across all gauges**, one warning across all gauges (e.g. oil temp flashes on every screen).
- **Linked pages:** a swipe on one gauge can page the others (a "track" set, a "cruise" set), or each stays independent.
- **One log** on the leader with every gauge's channels, GPS and G-force in it.
- **Shared GPS** so a follower can show speed, lap delta or a perf timer without its own GPS.

## Data flow

1. Gauges send `SUBSCRIBE` (channel list + wanted rate) whenever their screen changes, and every 2 s.
2. Hub builds a poll plan (8 DIDs per UDS 0x22 request, faster channels more often) and broadcasts `DATA`.
3. Leader merges `DATA` + its GPS + IMU into the log and broadcasts `GPS` at the fix rate.
4. Phone connects to the leader over BLE: live data, logs, layout files, firmware. Files for other devices
   are relayed by the leader over ESP-NOW (`FILE` messages); firmware goes directly to each device over BLE.

## Firmware updates

Releases are published as GitHub releases with a `manifest.json` (device kind, board, version, sha256, url).
The app checks the manifest, downloads, and pushes the image over BLE using the OTA ops in protocol.md.
The bootloader keeps the previous image: if the new one fails to boot three times it rolls back.

## ECU flashing (deliberately out of scope for now)

Tune flashing is not part of the hub or app until the legal and brick-risk review in the PRD is done.
SimosTools / VW_Flash already do it; the hub must not lock users out of those tools (it stays off the bus
while sleeping and the app has a "release the bus" button).
