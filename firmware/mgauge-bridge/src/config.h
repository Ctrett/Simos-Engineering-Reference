#pragma once

// ---- ESP-NOW ----
// Wi-Fi channel the M-Gauge listens on. The capture showed an M-Gauge host on channel 1.
#define ESPNOW_CHANNEL 1
// How often the full set of frames is broadcast (an M-Gauge host sends every ~100 ms).
#define SEND_INTERVAL_MS 50
// Stop broadcasting if the ECU hasn't answered for this long (gauge then shows no data).
#define DATA_STALE_MS 2000

// ---- CAN (env:twai) ----
// SN65HVD230: CTX -> TWAI_TX_PIN, CRX -> TWAI_RX_PIN. GPIO4/5 are free on every
// ESP32-S3-DevKitC-1 variant (avoid GPIO35-37 on R8/octal-PSRAM boards).
#define TWAI_TX_PIN 4
#define TWAI_RX_PIN 5

// ---- Bluetooth (env:a0_ble) ----
// Leave empty to connect to the first esp32-isotp-ble-bridge found, or set the A0's BLE name.
#define A0_NAME_FILTER ""

// ---- Polling ----
#define MIN_REQUEST_GAP_MS 15
#define REQUEST_TIMEOUT_MS 400

// ---- data source (set by the PlatformIO env) ----
#ifndef SOURCE_TWAI
#define SOURCE_TWAI 0
#endif
#ifndef SOURCE_A0_BLE
#define SOURCE_A0_BLE 0
#endif
#ifndef SOURCE_DEMO
#define SOURCE_DEMO 0
#endif
