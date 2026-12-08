# Halo: product requirements and roadmap

*Working codename. Owner: Claude (acting PM/lead). Last updated 2026-12-06.*

## 1. The bet

People with VW/Audi MQB cars (Golf R/GTI, Audi S3/A3, Tiguan, Arteon) who mod their cars want live engine data,
datalogs and performance numbers. Today they piece it together from several things:
- a $400–565 single-value P3 vent gauge
- a $675–770 Accessport
- a $130–200 Dragy for 0-60
- SimosTools on a phone for logs

**Halo** replaces that stack with one ecosystem:
- round AMOLED gauges that look like OEM parts
- one OBD hub
- one phone app where you design every screen, pull logs, see run history and update everything over the air

Several gauges work as one cluster. The hardware costs well under $100 per gauge.

Nobody sells an AMOLED ESP32 car gauge yet, and no competitor treats multiple gauges as one system.
The research found only DIY builds; Etsy, Tindie and AliExpress still need checking directly.

## 2. Users

| Persona | Wants | Today they use |
|---|---|---|
| **Daily modder** (stage 1–2, street) | Boost, temps, knock at a glance; a warning before something breaks; clean install | P3 gauge, phone mount |
| **Weekend racer** (track/drag) | Lap times with delta, 0-60 / 1/4 mile, logs to send the tuner | Dragy, RaceChrono, AiM Solo |
| **Tuner/shop** | Reliable logs from customers in a known format | Datazap uploads, SimosTools CSVs |

## 3. Product principles

1. **Glanceable first.** Big numbers, colour means something (amber = watch it, red = act), nothing to read while driving.
2. **Never get in the way of the car or of other tools.** The hub is read-only on the bus and sleeps with the car. SimosTools / VW_Flash keep working.
3. **The phone is optional while driving.** Gauges work alone; the app is for setup, logs and updates.
4. **Open formats.**
   - Layouts are JSON.
   - Logs are CSV that Datazap and MegaLogViewer read.
   - RealDash/DBC import is planned.
   This is what will draw a community.
5. **One spec, many clients.** `spec/` is the contract between the firmware and the app.

## 4. Scope

### MVP ("Halo 1"): personal use, the user's own A3

| Area | Must have | Status |
|---|---|---|
| Hub | CAN polling of Simos 18, demand-driven scheduler, ESP-NOW v2, pairing, sleep, M-Gauge compatibility | Built, being reviewed |
| Gauge | Layout-driven screens, 9 built-in screens, alerts, shift light, linked pages, GPS perf and lap timer, microSD logs, BLE, OTA | **Compiles, not yet run on hardware** |
| App (Android) | Garage (pair/devices), Live, Gauge editor with WYSIWYG preview, Logs viewer/share, Firmware update, Settings; demo mode | Built, being reviewed |
| Multi-gauge | Leader election, shared GPS/timing, shared alerts, link groups, config relay | Built in firmware |

### Halo 1.x
- iOS: the app is Flutter, so most of the work is permissions, BLE background behaviour and TestFlight.
- Firmware releases from GitHub Releases with a manifest and in-app update notices.
- Event-triggered logging: a rolling pre-buffer that saves ±30 s around a knock spike, over-temperature or hard pull.
- Track library (auto start/finish line), sector times, predictive lap delta, VBO/RaceChrono export.
- Health insights:
  - knock trend against intake temperature and fuel
  - "your car pulled 2° more timing than last week in the same conditions"
  - GPS "dyno" power estimate from speed and mass
- Community layout gallery: share a screen by link or QR code.
- More data:
  - DSG (DQ250/DQ381) temperatures and clutch slip
  - Haldex
  - more Simos DIDs
  - "custom channel" editor in the app
- Hub on an Macchina A0 (BLE) for people who don't want to build a dongle. The leader gauge does the polling.

### Post-MVP priority order (agreed with owner, 2026-12-08)
1. **M2 car test** (below).
2. **Fault codes:** read/clear DTCs and freeze frames on the engine ECU, then scan other modules (UDS 0x19/0x14 via the hub). Generic code text; no copying of proprietary VW label databases.
3. **Android Auto, sideload:** the phone mirrors chosen gauge screens to the car display. Personal use via AA developer mode; a Play-compliant template version only if the product ships.
4. **iOS app.**
5. **Service resets and curated adaptations:** oil service, battery registration, throttle body adaptation. Each tested on the owner's car, with confirm and backup of the old value. No open-ended coding editor.

### Explicitly not now
- **ECU tune flashing.** See section 7. Revisit only as a separate product after a legal review. For the owner's own car, SimosTools keeps doing this; the hub must not interfere.
- Cars other than VW/Audi MQB Simos 18. The architecture allows car profiles (`spec/cars/*.yaml`), but every new ECU needs real testing.
- Writing to the car (coding, adaptations). That is OBDeleven's territory and needs a different risk posture.

## 5. Competitive landscape (from research, Dec 2026)

| Product | Price | Strength | Gap Halo fills |
|---|---|---|---|
| P3 V3 vent gauge | $389–565 | OEM-fit, reliable | One small value at a time, no GPS, no logs to phone |
| COBB Accessport V3 | $675–770 | Tuning + gauges | Expensive, locked to one car, not a dash display |
| OBDeleven | $70–240/yr | Coding | Subscription, not a gauge |
| Dragy / Pro | $130–199 | 25 Hz GPS timing | No engine data |
| RaceChrono Pro | $20 | Great timing app | Phone on the dash, slow ELM327 readers |
| AiM Solo 2 DL | $879–899 | Track reference | Expensive, generic |
| SimosTools / simos.app | free / ? | Simos logging + flashing | Phone only, no dash display |

## 6. Pricing hypothesis (only if we sell)

| Item | BOM estimate | Price idea |
|---|---|---|
| Hub (OBD-shell PCB) | ~$12–18 | bundled |
| Gauge (AMOLED 1.75 GPS + printed vent/pillar mount) | ~$35–45 board + ~$5 mount | – |
| **Starter kit** (hub + 1 GPS gauge) | ~$60 | **$249** |
| Extra gauge (no GPS) | ~$35 | **$129** |
| App | – | Free. A one-time or yearly "Pro" (track tools, cloud sync, insights) is a later decision |

This undercuts a P3 at the starter price while doing far more. Validate it with ~20 owners on an MQB forum before building inventory.

## 7. Risks and decisions

| Risk | Decision / mitigation |
|---|---|
| **EPA/CARB: tuning tools.** COBB paid $2.9M (2024); distributors paid $3.6M and $7.4M (2025) | No ECU flashing in Halo. Read-only on the bus. If flashing ever happens, it is a separate product/entity, limited to stock or CARB-EO files, after a lawyer reviews it |
| **FCC/CE** for a radio product | The ESP32-S3 module is pre-certified for the radio itself. The finished product still needs Part 15B (SDoC) plus labelling. Check that the Waveshare board's antenna matches its module grant. Budget ~$3–6k for lab testing before selling |
| **Library licences** | flutter_blue_plus requires payment for commercial use, so we use flutter_reactive_ble (BSD). No GPL code in firmware or app: SimosTools and WiCAN are reference only. VW_Flash (BSD-2) is usable |
| **M-Gauge licence** (non-commercial, no modified copies) | Not shipped or modified. The hub only stays wire-compatible |
| **Bus safety:** hub polling disturbs other tools or the car | Polls only when the engine runs or the hub is asked, has a minimum request gap, stays off while sleeping, and has a "release bus" command (planned) |
| **Two cars at a meet** | Network id + pairing (built) |
| **Trademark** | "Halo" is a placeholder. Run a trademark search before any public use. Don't use "Wavetrac", which is an existing differential brand |
| **Hardware supply** | Waveshare board is a single source. Plan a custom gauge PCB at volume ≥ 200 |

## 8. Roadmap

| Milestone | Goal | Exit criteria |
|---|---|---|
| **M0 Proof** ✅ | Data on a gauge | Bridge → stock M-Gauge works (seen on video) |
| **M1 Desk** (now) | Every piece runs on the bench | Hub demo + gauge + app talk to each other: live values, layout sent from app shows on gauge, log downloaded, OTA works |
| **M2 Car** | One gauge in the A3 for 2 weeks | No dropouts, no bus faults, sleep works (battery drain < 1 mA asleep), logs open in Datazap |
| **M3 Cluster** | 2–3 gauges | Shared alerts, link groups and leader timing work in the car; lap timer validated against RaceChrono |
| **M4 Beta** | 5–10 outside users | Custom hub PCB, printed mounts, iOS TestFlight, install guide, crash/bug reporting |
| **M5 Launch gate** | Decide to sell | FCC SDoC done, legal review done, pricing validated, 50 pre-orders |

## 9. Success metrics

- **Engineering:**
  - ECU-to-gauge latency < 80 ms
  - ≥ 20 Hz on the active screen's channels
  - 0 crashes per 10 h of driving
  - 100% of OTA updates either succeed or roll back
- **Product:**
  - time from unboxing to first live screen < 10 min
  - ≥ 70% of beta users edit a layout in their first week
  - ≥ 1 shared layout per 5 users

## 10. Open questions for the owner

1. Is the target car list MQB Simos 18 only for Halo 1, or does a friend's car (EA888 Gen3 in a different platform, a DSG) need to be included early?
2. Gauge placement: vent, A-pillar pod or dash top? This decides the mounts to design first.
3. Pro/subscription features: is a yearly fee acceptable for cloud and track features, or only one-time purchases?
