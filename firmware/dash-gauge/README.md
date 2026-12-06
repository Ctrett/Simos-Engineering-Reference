# Dash gauge

Custom firmware for the **Waveshare ESP32-S3-Touch-AMOLED-1.75** (the **-G** version has the GPS)
that replaces M-Gauge with gauges built for a Simos 18 car, plus:

- **Datalogging** to microSD (CSV, 10 Hz, starts on its own when the engine runs or the car moves)
- **GPS performance timer**: 0-30, 0-60, 60-130 mph (or 0-100 km/h), 1/8 and 1/4 mile with trap speed
- **Lap timer** with a live delta to your best lap
- **G-meter** from the built-in IMU

It's a personal project, not a product: it has only been compiled, not yet run on the gauge.

## Where the ECU data comes from

| Build | Flash this | Needs |
|---|---|---|
| `espnow` (recommended) | `release/dash-gauge_espnow_0x0.bin` | The DevKit dongle running **mgauge-bridge** (`twai` or `a0_ble`). Same dongle also works with stock M-Gauge. |
| `a0_ble` | `release/dash-gauge_a0_ble_0x0.bin` | Just the Macchina A0 in the OBD port. The gauge polls the ECU itself over Bluetooth. SimosTools can't use the A0 at the same time. |

For the timing screen to show all four cylinders, re-flash the dongle with the current
`mgauge-bridge` images (they add frame 0x5F0 with knock per cylinder). The older images
only send the worst cylinder.

## Flashing

Same as before: <https://espressif.github.io/esptool-js/> in Chrome, connect the gauge over USB-C,
**Program**, file at address **0x0**. To go back to M-Gauge, flash its own image the same way.

## Screens

Tap to move to the next screen. Hold for 1 second to run the screen's action.

| Screen | Shows | Hold |
|---|---|---|
| Boost | Boost dial, target marker, peak (amber), wastegate % | Reset peak |
| RPM | RPM dial, gear, speed; flashes red at the shift point | Reset peak |
| Temps | Oil, coolant, intake air, with warning colours | Reset peak |
| Lambda | Actual vs target, AFR; turns red if lean under boost | Reset peak |
| Timing | Ignition timing and knock pull for each cylinder | Reset peak |
| G-meter | Live dot with trail, peak lateral / accel / brake | Zero (car level and still) |
| Performance | Live speed, last and best times | Hold **3 s**: clear best times |
| Lap | Current lap, delta to best, last, best | Set start/finish line (see below) |
| Status | Data link, GPS satellites and update rate, SD card, battery | – |

Order, units, warning limits and shift point are in `src/config.h`.

### Performance timer

1. Wait for a GPS fix (Status screen shows satellites).
2. Come to a full stop. After 1 second the screen shows **READY**.
3. Launch. Timing starts at the first movement, so there's no button to press.
4. Lift or brake when you're done. Results show as a pop-up and in the list. Best times (amber) are
   kept after power-off.

Times are from GPS speed and distance, interpolated between fixes. By default there's **no 1-foot
rollout** (dragstrip timeslips use rollout, which makes them ~0.2-0.3 s quicker); set
`PERF_ROLLOUT_1FT 1` in `config.h` to match a timeslip.

### Lap timer

Hold the screen on the Lap page while you drive over your start/finish line (above 10 km/h). The line
is saved, so you only do this once per track. Hold again while stopped to clear it.
The delta is green when you're ahead of your best lap.

## Datalogs

On the microSD card (FAT32):

- `log_0001.csv`, `log_0002.csv`, ... one file per drive. Columns: time, UTC, lat/lon, GPS speed,
  course, satellites, HDOP, every ECU value, lateral and longitudinal G.
  Opens in Excel, or in any datalog viewer that reads CSV.
- `perf.csv`: every performance result with time and trap speed.

A blinking red dot at the top of the screen means it's recording.

## Not verified yet

Things that depend on the hardware and are worth checking first:

- **GPS rate**: it asks the LC76G for 10 Hz. The Status screen shows the rate it actually gets.
  At 1 Hz the timer still works but is less precise.
- **Mounting**: the G-meter assumes the screen faces you, upright. Zero it once mounted.
- **Screen-off**: it goes dark 90 s after the engine stops and the car stops moving. Tap to wake.

## Building

PlatformIO: `pio run -e espnow` or `pio run -e a0_ble`. The flashable image is
`.pio/build/<env>/firmware.factory.bin`.
