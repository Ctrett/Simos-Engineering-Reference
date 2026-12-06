// User settings for the dash gauge. Change these, rebuild, reflash.
#pragma once

// ---- Units ----
#define UNITS_PSI          1      // 1 = boost in psi, 0 = bar
#define UNITS_FAHRENHEIT   1      // 1 = temps in °F, 0 = °C
#define UNITS_MPH          1      // 1 = speed in mph, 0 = km/h

// ---- Gauge ranges / warnings ----
#define BOOST_MIN_PSI      -15.0f
#define BOOST_MAX_PSI       30.0f
#define BOOST_WARN_PSI      26.0f
#define RPM_MAX           7000.0f
#define SHIFT_RPM         6300.0f // shift light: red ring on every screen, RPM screen flashes
#define OIL_WARN_C         130.0f
#define COOLANT_WARN_C     110.0f
#define IAT_WARN_C          60.0f
#define KNOCK_WARN_DEG       3.0f // per-cylinder timing pull shown red above this
#define G_MAX                1.2f // G-force screen full scale

// ---- Screens ----
// Order of screens (tap to go to the next). Remove the ones you don't want.
//   0 boost  1 temps  2 timing/knock  3 lambda  4 RPM  5 G-force
//   6 performance (0-60, 1/4 mile ...)  7 lap timer  8 status
#define SCREEN_ORDER       {0, 4, 1, 3, 2, 5, 6, 7, 8}
#define BRIGHTNESS         200    // 0-255
#define SCREEN_OFF_AFTER_S  90    // blank after this long with engine off, not moving, untouched

// ---- GPS (-G board, LC76G) ----
#define GPS_FIX_INTERVAL_MS 100   // ask the GPS for 10 fixes/s (it falls back to what it supports)
#define GPS_I2C_STEP_MS      10   // wait between I2C steps when reading the LC76G
#define I2C_HZ           400000   // shared bus (touch, IMU, GPS). Try 100000 if the GPS isn't found

// ---- Performance timer ----
#define PERF_ROLLOUT_1FT     0    // 1 = start the clock after 1 ft of movement (drag-strip style)
#define PERF_LAUNCH_KMH    1.0f   // a run starts when GPS speed passes this from standstill

// ---- Lap timer ----
#define LAP_LINE_HALF_WIDTH_M 20.0f  // how far either side of the line still counts as crossing it
#define LAP_MIN_S            15.0f   // ignore line crossings closer together than this

// ---- Logging (microSD) ----
#define LOG_HZ               10   // rows per second while the engine runs or the car moves
#define LOG_STOP_AFTER_S     15   // close the file after this long engine off and stopped

// ---- Data source ----
#define ESPNOW_CHANNEL        1   // the bridge sends on every channel, so any fixed one works
#define DATA_STALE_MS      2000   // show "--" if no data for this long
#define A0_NAME_FILTER       ""   // env:a0_ble: empty = first ISO-TP bridge found
#define MIN_REQUEST_GAP_MS   15
#define REQUEST_TIMEOUT_MS  400

#ifndef SOURCE_ESPNOW
#define SOURCE_ESPNOW 0
#endif
#ifndef SOURCE_A0_BLE
#define SOURCE_A0_BLE 0
#endif
