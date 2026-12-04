// User settings for the vent gauge. Change these, rebuild, reflash.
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
#define SHIFT_RPM         6300.0f // shift light (screen flashes red at/above this)
#define OIL_WARN_C         130.0f
#define COOLANT_WARN_C     110.0f
#define IAT_WARN_C          60.0f
#define KNOCK_WARN_DEG       3.0f // per-cylinder timing pull shown red above this
#define G_MAX                1.2f // G-force screen full scale

// ---- Display ----
#define BRIGHTNESS         200    // 0-255
#define START_SCREEN         0    // 0 boost, 1 temps, 2 timing/knock, 3 lambda, 4 G-force, 5 RPM
#define SCREEN_OFF_AFTER_S  60    // blank the screen after this many seconds with no ECU data / engine off

// ---- BLE / polling ----
// Leave empty to connect to the first device advertising the ISO-TP bridge service.
// Put your A0's BLE name here if you have more than one bridge nearby.
#define A0_NAME_FILTER      ""
#define MIN_REQUEST_GAP_MS   15   // minimum time between ECU requests
#define REQUEST_TIMEOUT_MS  400
