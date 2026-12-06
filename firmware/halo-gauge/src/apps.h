// Built-in full-screen apps used by layout "app" widgets, plus their touch actions.
#pragma once
#include <Arduino.h>

namespace apps {
void begin(bool imuOk);
void loop();                        // IMU sampling
float gLat();
float gLong();
const char* holdAction(const char* app, uint32_t heldMs);   // returns toast text or nullptr
uint32_t holdTimeMs(const char* app);                       // how long to hold for the action
extern bool bleConnected;
}  // namespace apps
