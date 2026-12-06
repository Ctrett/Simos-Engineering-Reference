// CSV datalogging to microSD (SDMMC 1-bit: CLK 2, CMD 1, D0 3), format in spec/protocol.md section 3.
#pragma once
#include <Arduino.h>

namespace logger {
void begin();
void loop(bool active);       // active = engine running or car moving
void mark();                  // bookmark the next row
void perfResult(const char* name, float t, float trapKmh);
bool cardOk();
bool recording();
const char* file();
uint32_t rows();
}  // namespace logger
