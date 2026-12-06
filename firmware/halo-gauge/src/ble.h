// BLE link to the phone app.
#pragma once
#include <Arduino.h>

namespace ble {
void guardBoot();     // call first in setup(): rolls back a firmware update that keeps crashing
void begin();         // after net::begin() (uses the device id)
void loop();
bool isConnected();
extern void (*onSettingsChanged)(const char* key);   // key, or a file path written under /cfg
extern void (*onEvent)(const uint8_t* p, int n);
}  // namespace ble
