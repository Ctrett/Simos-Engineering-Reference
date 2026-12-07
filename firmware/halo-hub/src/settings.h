// Hub settings (spec/protocol.md "Settings keys"): name, alerts, shift, mgauge_compat.
// Stored as one JSON document in NVS (Preferences namespace "halo", key "settings").
#pragma once
#include <Arduino.h>

#include "alerts.h"

namespace settings {

struct Data {
  char name[32];
  bool mgaugeCompat;
  halo::AlertRule alerts[halo::AlertEngine::MAX_RULES];
  int alertCount;
  float shiftRpm[halo::ShiftLight::MAX_STAGES];
  int shiftCount;
};

void begin();                    // load from NVS (defaults for anything missing)
const Data& get();

// BLE GET/SET. Return a cmd status: 0 ok, 2 bad args, 3 not found (unknown key), 5 io error.
uint8_t getJson(const char* key, String& out);
uint8_t setJson(const char* key, const char* json, size_t len);

}  // namespace settings
