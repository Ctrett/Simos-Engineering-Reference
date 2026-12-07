# Halo app (Flutter)

The phone app for the Halo gauge system. It finds Halo devices over BLE, shows live data, edits gauge
layouts, downloads and views logs, runs firmware updates and changes device settings. The contract with
the firmware is `../spec/` (protocol.md, layout.md, channels.yaml). Change the spec first, then the code.

Package `com.halo.gauge`, app name "Halo". Android minSdk 26, compileSdk 37 (needs the `platforms;android-37.0` SDK package; permission_handler_android requires it). The iOS project is generated but has not been built.

## Build

```sh
flutter pub get
flutter analyze
flutter test                        # protocol, transport and widget tests
flutter build apk --release         # signed with the debug key unless android/key.properties exists
```

Release signing: create `android/key.properties` with `storeFile`, `storePassword`, `keyAlias` and
`keyPassword`. It is gitignored. Without that file the release build uses the debug key.

Screenshots: `HALO_SCREENSHOTS=/some/dir flutter test test/ui/screens_test.dart` writes phone-size PNGs
of every main screen, plus each built-in layout at 466x466. They use demo data and the bundled Roboto font.

Built-in layouts: `tool/sync_assets.sh` copies `../spec/layouts/*.json` to `assets/layouts/`. A test fails
when the two folders differ. Channel tables: `lib/gen/channels_gen.dart` comes from
`../tools/gen_channels.py`. Do not edit it by hand.

## Demo mode

The Garage always lists a **demo gauge** (`Halo-Gauge-DE0001`, a leader with GPS and SD) and a **demo hub**
on the same car network. They are simulated in Dart (`lib/transport/demo_device.dart`) and speak the real
byte protocol: cmd framing, READ/WRITE with CRC32, OTA with SHA-256, LIVE and GET/SET. The demo gauge
has every built-in screen in `/cfg/screens` and sample logs in `/logs`. While nothing is connected, Live
and the editor run on the in-app simulator (`lib/transport/simulator.dart`).

## Code layout

```
lib/
  gen/channels_gen.dart      generated channel table (do not edit)
  protocol/                  pure Dart, no Flutter imports
    bytes.dart crc32.dart    LE reader/writer, CRC-32 (zlib)
    packets.dart             UUIDs, DATA payload, ESP-NOW header, cmd ops/status, request payloads,
                             bulk chunks, advert parsing, INFO / LIST JSON
    layout.dart              layout v1 model; keeps unknown fields and widget types on a round trip
    log_csv.dart             halo-log v1 parser and writer
    units.dart derived.dart  display units; evaluator for channels.yaml `formula` (boost = map - baro, ...)
  transport/
    link.dart                HaloLink / HaloScanner interfaces (one connection = 4 characteristics)
    ble_link.dart            flutter_reactive_ble implementation and runtime permissions
    demo_device.dart         simulated device, DemoLink and DemoScanner
    session.dart             HaloSession: request/response matching, READ ranges with CRC and retry,
                             WRITE/OTA streaming with 16 KB / 32 KB flow control, LIVE
    simulator.dart           deterministic fake car (30 s drive cycle on a lap)
  state/                     ChangeNotifiers: AppSettings, DeviceManager, LiveData, LayoutStore, LogStore
  ui/                        screens; layout_painter.dart renders layout JSON (used by the editor and thumbnails)
```

State uses `provider` and plain ChangeNotifiers. LiveData ticks about 30 times a second. Painters get it
passed in and repaint from it directly; it is not a Provider. Screens report which channels they show
(`setDemand`), and the device is asked only for the wire channels behind them. Derived channels are
computed in the app.

## Status

Done (MVP):
- Garage: scan for the service UUID, group by network id from manufacturer data, connect, show the INFO JSON. Demo devices.
- Live: tile grid, choice of channels, psi/bar/kPa, °F/°C, mph/km/h, peaks, sparklines, alert colours.
- Gauges: CustomPainter for every widget type in layout.md (`app` draws a placeholder), animated with live
  or simulated values. Editor: select or drag on the canvas, change channel, colour, range, font, align and
  geometry, add, delete and reorder widgets, save as local JSON, "Send to gauge" (WRITE_BEGIN/bulk/WRITE_END,
  then SET `screens`), reorder the gauge's pages and save with SET `screens`.
- Logs: LIST /logs, download with READ (64 KB ranges, CRC32, retry), local store. Viewer has a multi-channel
  chart, scrubber, marks, an OSM map track (flutter_map) and CSV share.
- Firmware: local .bin (file picker) or manifest URL, OTA_BEGIN/bulk/OTA_END with SHA-256 and progress.
- Device settings: name, units, brightness/auto_dim, link group, role, shift stages, alerts, log, mgauge_compat.

Not done / known gaps:
- Not tested on real hardware or a phone yet. Only unit, widget and demo tests have run.
- No 2M PHY request (flutter_reactive_ble has no PHY API). MTU 517 and high connection priority are requested.
- GitHub releases manifest: TODO in `lib/ui/firmware_screen.dart`. The manifest schema is a guess.
- No RELAY (files for followers through the leader), no pairing UI beyond "Pair gauge" on a hub, no run history.
- The editor does not snap to a grid and has no undo. Colours are theme names or a few presets; there is no free hex picker.
- `app` widgets (gmeter/perf/lap/status) are placeholders in the preview.
- The iOS build has not been tried. Bluetooth usage strings are set in Info.plist.

## Dependency licences

All direct and transitive dependencies are MIT, BSD or Apache-2.0, except `dbus` (MPL-2.0). `dbus` comes in
only through `file_picker_linux` (Linux desktop) and is not part of Android/iOS builds. Roboto fonts are Apache-2.0.
OSM tiles need the "© OpenStreetMap contributors" credit (shown on the map) and must follow the OSMF tile usage
policy. For production use, a commercial tile provider or our own tile server is probably needed.
