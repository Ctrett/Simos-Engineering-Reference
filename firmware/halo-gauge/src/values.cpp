#include "values.h"
#include "config.h"

using namespace halo;

namespace values {
namespace {
float gVal[CHANNEL_COUNT];
uint32_t gAt[CHANNEL_COUNT];
uint32_t gEcuAt = 0;
Units gUnits;
bool gInit = false;
void init() {
  if (gInit) return;
  for (int i = 0; i < CHANNEL_COUNT; i++) gVal[i] = NAN, gAt[i] = 0;
  gInit = true;
}
bool fresh(int i) {
  // GPS / IMU / timer channels are set locally and kept fresh by their producers
  return gAt[i] && millis() - gAt[i] < DATA_STALE_MS;
}
}  // namespace

int indexOf(uint16_t id) {
  for (int i = 0; i < CHANNEL_COUNT; i++)
    if (CHANNELS[i].id == id) return i;
  return -1;
}

void set(uint16_t id, float v) {
  init();
  int i = indexOf(id);
  if (i < 0) return;
  gVal[i] = v;
  gAt[i] = millis();
}

float raw(uint16_t id) {
  init();
  int i = indexOf(id);
  return i < 0 ? NAN : gVal[i];
}

static float stored(uint16_t id) {
  int i = indexOf(id);
  return (i < 0 || !fresh(i)) ? NAN : gVal[i];
}

float get(uint16_t id) {
  init();
  switch (id) {   // derived channels (spec/channels.yaml "formula")
    case CH_BOOST: {
      float m = stored(CH_MAP), b = stored(CH_BARO);
      return isnan(m) ? NAN : m - (isnan(b) ? 101.3f : b);
    }
    case CH_BOOST_TARGET: {
      float m = stored(CH_MAP_TARGET), b = stored(CH_BARO);
      return isnan(m) ? NAN : m - (isnan(b) ? 101.3f : b);
    }
    case CH_KNOCK_MAX: {
      float w = NAN;
      for (uint16_t k : {CH_KNOCK1, CH_KNOCK2, CH_KNOCK3, CH_KNOCK4}) {
        float x = stored(k);
        if (!isnan(x) && (isnan(w) || x < w)) w = x;
      }
      return w;
    }
    case CH_AFR: {
      float l = stored(CH_LAMBDA);
      return isnan(l) ? NAN : l * 14.7f;
    }
    default: return stored(id);
  }
}

uint32_t lastEcuAt() { return gEcuAt; }
void markEcu() { gEcuAt = millis(); }
bool engineRunning() {
  float r = get(CH_RPM);
  return !isnan(r) && r > 300;
}

Units& units() { return gUnits; }

float toDisplay(Unit u, float v) {
  if (isnan(v)) return v;
  switch (u) {
    case U_KPA: return gUnits.pressure == 0 ? v * 0.1450377f : gUnits.pressure == 1 ? v / 100.0f : v;
    case U_C: return gUnits.temp == 0 ? v * 1.8f + 32.0f : v;
    case U_KMH: return gUnits.speed == 0 ? v / 1.609344f : v;
    default: return v;
  }
}
float fromDisplay(Unit u, float v) {
  if (isnan(v)) return v;
  switch (u) {
    case U_KPA: return gUnits.pressure == 0 ? v / 0.1450377f : gUnits.pressure == 1 ? v * 100.0f : v;
    case U_C: return gUnits.temp == 0 ? (v - 32.0f) / 1.8f : v;
    case U_KMH: return gUnits.speed == 0 ? v * 1.609344f : v;
    default: return v;
  }
}
const char* unitLabel(Unit u) {
  switch (u) {
    case U_KPA: return gUnits.pressure == 0 ? "psi" : gUnits.pressure == 1 ? "bar" : "kPa";
    case U_C: return gUnits.temp == 0 ? "\xb0" "F" : "\xb0" "C";
    case U_KMH: return gUnits.speed == 0 ? "mph" : "km/h";
    case U_RPM: return "rpm";
    case U_PCT: return "%";
    case U_DEG: return "deg";
    case U_V: return "V";
    case U_NM: return "Nm";
    case U_KRPM: return "krpm";
    case U_G: return "g";
    case U_S: return "s";
    case U_LAMBDA: return "";
    default: return "";
  }
}
}  // namespace values
