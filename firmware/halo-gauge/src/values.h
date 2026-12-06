// Latest value of every channel (channels_gen.h), from the hub, the GPS/IMU or computed.
#pragma once
#include <Arduino.h>
#include "channels_gen.h"

namespace values {
void set(uint16_t id, float v);          // stamps the time
float get(uint16_t id);                  // NAN if unknown or older than DATA_STALE_MS; derived channels computed
float raw(uint16_t id);                  // last value regardless of age
uint32_t lastEcuAt();                    // millis() of the last value from the hub, 0 = never
void markEcu();
int indexOf(uint16_t id);                // index into halo::CHANNELS, -1 if unknown
bool engineRunning();

// ---- display units ----
struct Units { uint8_t pressure = 0, temp = 0, speed = 0; };  // pressure 0 psi 1 bar 2 kPa; temp 0 F 1 C; speed 0 mph 1 km/h
Units& units();
float toDisplay(halo::Unit u, float v);   // base unit -> display unit
float fromDisplay(halo::Unit u, float v);
const char* unitLabel(halo::Unit u);
}  // namespace values
