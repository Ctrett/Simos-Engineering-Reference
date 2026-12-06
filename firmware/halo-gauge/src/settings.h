// Gauge settings, stored as JSON in LittleFS /cfg/settings.json (keys from spec/protocol.md).
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

namespace settings {
constexpr int MAX_SCREENS = 12;
constexpr int MAX_ALERTS = 16;

struct Alert { uint16_t ch; float warn, crit; bool below; };   // base units; below = alert when value < limit

struct Settings {
  char name[17] = "Gauge";
  uint8_t pressure = 0, temp = 0, speed = 0;   // see values::Units
  char screens[MAX_SCREENS][32];
  int screenCount = 0;
  uint8_t linkGroup = 0;
  uint8_t brightness = 200;
  bool autoDim = true;
  uint16_t screenOffS = 90;
  Alert alerts[MAX_ALERTS];
  int alertCount = 0;
  float shiftRpm[4] = {5800, 6000, 6200, 6400};
  uint8_t logHz = 20;
  bool logAuto = true;
  uint8_t role = 0;                            // 0 auto, 1 leader, 2 follower
};

Settings& get();
void begin();                                  // mounts LittleFS, loads (or creates) settings, installs built-in screens
bool save();
bool setKey(const char* key, JsonVariantConst value);   // apply one key; false if unknown/bad
void getKey(const char* key, JsonDocument& out);         // fills out with the key's value
}  // namespace settings
