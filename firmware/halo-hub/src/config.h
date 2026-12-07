#pragma once

// ---- firmware ----
#define FW_MAJOR 0
#define FW_MINOR 1
#define FW_PATCH 0
#define FW_VERSION_STR "0.1.0"
#define BOARD_NAME "esp32-s3-devkitc-1"
#define DEFAULT_NAME "Halo Hub"

// ---- ESP-NOW (spec/protocol.md section 1) ----
#define HALO_WIFI_CHANNEL 1          // fixed for v2
#define HELLO_INTERVAL_MS 2000
#define PAIR_WINDOW_BOOT_S 60        // pairing opens this long at power-up when no gauge is paired
#define PAIR_OFFER_INTERVAL_MS 1000  // PAIR offer broadcast rate while pairing is open
#define MAX_PAIRED 16
#define DATA_STALE_MS 2000           // a value older than this counts as "not available"
#define EVENT_REPEAT_MS 1000         // active ALERT / SHIFT events are re-broadcast this often

// ---- M-Gauge compatibility (WEGM / MaxxECU frames) ----
// Default for the `mgauge_compat` setting.
#define MGAUGE_COMPAT_DEFAULT true
// Frame burst interval (an M-Gauge host sends every ~100 ms).
#define MGAUGE_INTERVAL_MS 100
// 0: WEGM frames go out on Halo's channel 1 only (the M-Gauge must be on channel 1).
// 1: like mgauge-bridge, every burst is repeated on channels 1-13. Costs ~40 ms off channel 1 per
//    burst, so Halo gauges lose packets and DATA latency goes up. Only for an M-Gauge that won't sit on 1.
#define MGAUGE_SWEEP_ALL_CHANNELS 0

// ---- CAN (env:hub) ----
// SN65HVD230: CTX -> TWAI_TX_PIN, CRX -> TWAI_RX_PIN (same as mgauge-bridge env:twai).
#define TWAI_TX_PIN 4
#define TWAI_RX_PIN 5

// ---- Polling (see lib/halo_core/scheduler.h) ----
#define MIN_REQUEST_GAP_MS 15
#define REQUEST_TIMEOUT_MS 400
#define IDLE_RATE_SCALE 0.25f        // no subscriber and M-Gauge compat off: default rates x this

// ---- Sleep (env:hub only), same as mgauge-bridge ----
// OBD pin 16 is live with the car off. With sleep on, the hub deep-sleeps when the ECU stops answering,
// wakes every SLEEP_CHECK_S seconds to read the battery voltage, and only starts again once the engine
// is running (alternator above VBAT_RUN_V) or there is traffic on the CAN wires.
// Needs a divider from OBD pin 16 to VBAT_ADC_PIN: 100k to pin 16, 22k to GND (+100nF across the 22k).
// Without the divider fitted, sleep is skipped automatically.
#define SLEEP_ENABLE 1
#define VBAT_ADC_PIN 6
#define VBAT_R_TOP_K 100.0f
#define VBAT_R_BOTTOM_K 22.0f
#define VBAT_RUN_V 13.2f
#define VBAT_STAY_V 13.0f
#define SLEEP_AFTER_MS 60000
#define SLEEP_CHECK_S 15

// ---- Status LED (DevKitC-1 WS2812 on GPIO48; v1.1 boards use GPIO38) ----
#define LED_ENABLE 1
#define LED_PIN 48
#define LED_BRIGHTNESS 24

// ---- OTA ----
// A new image must run this long (ESP-NOW up, no crash) before it is marked valid. If it resets before
// that, the bootloader rolls back to the previous image on the next boot.
#define OTA_CONFIRM_AFTER_MS 60000
#define OTA_FLOW_CONTROL_BYTES 16384

// ---- demo env ----
#define DEMO_ECU_LATENCY_MS 12       // fake ECU reply time
#define DEMO_REJECT_DID 0            // e.g. 0x437C to watch the scheduler drop an unsupported DID

// ---- data source (set by the PlatformIO env) ----
#ifndef HUB_SOURCE_TWAI
#define HUB_SOURCE_TWAI 0
#endif
#ifndef HUB_SOURCE_DEMO
#define HUB_SOURCE_DEMO 0
#endif
#if HUB_SOURCE_TWAI == HUB_SOURCE_DEMO
#error "Build one of the PlatformIO envs: hub or demo"
#endif
