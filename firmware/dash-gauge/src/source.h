// Where the ECU values come from. Fills PIDS[...].value (see pids.h).
#pragma once
#include <Arduino.h>

namespace source {
void begin();
void loop();
uint32_t lastDataAt();     // millis() of the last ECU data, 0 = never
uint32_t packets();        // frames / replies received so far
const char* status();      // short text for the status screen, nullptr when all is well
const char* name();
}  // namespace source
