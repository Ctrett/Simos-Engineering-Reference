// CSV datalogging to the microSD card (SDMMC 1-bit: CLK 2, CMD 1, D0 3).
#pragma once
#include <Arduino.h>

namespace logger {
void begin();
// active = engine running or car moving; gLat/gLong from the IMU
void loop(bool active, float gLat, float gLong);
void perfResult(const char* name, float t, float trapKmh);
bool cardOk();
bool recording();
const char* file();        // current / last log file name
uint32_t rows();
}  // namespace logger
