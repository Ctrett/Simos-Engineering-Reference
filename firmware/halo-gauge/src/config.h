// Build-time constants. User-facing settings (units, screens, alerts...) live in /cfg/settings.json
// and are changed from the phone app; see settings.h.
#pragma once

#define FW_VERSION_MAJOR 0
#define FW_VERSION_MINOR 3
#define FW_VERSION_STR "0.3.0"
#define BOARD_NAME "ws-amoled-175"

// ---- GPS (-G board, LC76G) ----
#define GPS_FIX_INTERVAL_MS 100   // ask the GPS for 10 fixes/s
#define GPS_I2C_STEP_MS      10
#define I2C_HZ           400000

// ---- Performance timer ----
#define PERF_ROLLOUT_1FT     0
#define PERF_LAUNCH_KMH    1.0f

// ---- Lap timer ----
#define LAP_LINE_HALF_WIDTH_M 20.0f
#define LAP_MIN_S            15.0f

// ---- Logging ----
#define LOG_STOP_AFTER_S     15

// ---- Network ----
#define HALO_WIFI_CHANNEL     1
#define DATA_STALE_MS      2000
#define G_MAX                1.2f
