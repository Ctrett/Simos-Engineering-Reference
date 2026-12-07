#include "settings.h"

#include <ArduinoJson.h>
#include <Preferences.h>

#include "channels_gen.h"
#include "config.h"

namespace settings {
namespace {

JsonDocument gDoc;   // what is stored; only validated keys get in
Data gData;
const char* const kKeys[] = {"name", "alerts", "shift", "mgauge_compat"};

bool knownKey(const char* k) {
  for (const char* x : kKeys)
    if (strcmp(x, k) == 0) return true;
  return false;
}

bool validate(const char* key, JsonVariantConst v) {
  if (!strcmp(key, "name")) return v.is<const char*>() && strlen(v.as<const char*>()) < sizeof(Data::name);
  if (!strcmp(key, "mgauge_compat")) return v.is<bool>();
  if (!strcmp(key, "alerts")) {
    if (!v.is<JsonArrayConst>() || v.size() > (size_t)halo::AlertEngine::MAX_RULES) return false;
    for (JsonVariantConst a : v.as<JsonArrayConst>()) {
      if (!a.is<JsonObjectConst>() || !a["ch"].is<const char*>()) return false;
      if (!halo::channelByKey(a["ch"].as<const char*>())) return false;
      bool w = a["warn"].is<float>(), c = a["crit"].is<float>();
      if (!w && !c) return false;
      if ((!a["warn"].isNull() && !w) || (!a["crit"].isNull() && !c)) return false;
    }
    return true;
  }
  if (!strcmp(key, "shift")) {
    if (!v.is<JsonObjectConst>() || !v["rpm"].is<JsonArrayConst>()) return false;
    JsonArrayConst r = v["rpm"].as<JsonArrayConst>();
    if (r.size() > (size_t)halo::ShiftLight::MAX_STAGES) return false;
    for (JsonVariantConst x : r)
      if (!x.is<float>()) return false;
    return true;
  }
  return false;
}

// gDoc -> gData (defaults for missing keys)
void apply() {
  const char* n = gDoc["name"] | DEFAULT_NAME;
  strlcpy(gData.name, n, sizeof(gData.name));
  gData.mgaugeCompat = gDoc["mgauge_compat"] | MGAUGE_COMPAT_DEFAULT;
  gData.alertCount = 0;
  for (JsonVariantConst a : gDoc["alerts"].as<JsonArrayConst>()) {
    const halo::ChannelInfo* c = halo::channelByKey(a["ch"] | "");
    if (!c || gData.alertCount >= halo::AlertEngine::MAX_RULES) continue;
    gData.alerts[gData.alertCount++] = {c->id, a["warn"] | NAN, a["crit"] | NAN};
  }
  gData.shiftCount = 0;
  for (JsonVariantConst x : gDoc["shift"]["rpm"].as<JsonArrayConst>())
    if (gData.shiftCount < halo::ShiftLight::MAX_STAGES) gData.shiftRpm[gData.shiftCount++] = x.as<float>();
}

bool save() {
  String s;
  serializeJson(gDoc, s);
  Preferences p;
  if (!p.begin("halo", false)) return false;
  bool ok = p.putString("settings", s) == s.length();
  p.end();
  return ok;
}

}  // namespace

void begin() {
  Preferences p;
  String s;
  if (p.begin("halo", true)) {
    s = p.getString("settings", "");
    p.end();
  }
  gDoc.clear();
  JsonDocument in;
  if (s.length() && !deserializeJson(in, s) && in.is<JsonObject>()) {
    for (JsonPair kv : in.as<JsonObject>())
      if (knownKey(kv.key().c_str()) && validate(kv.key().c_str(), kv.value())) gDoc[kv.key()] = kv.value();
  }
  apply();
}

const Data& get() { return gData; }

uint8_t getJson(const char* key, String& out) {
  if (!knownKey(key)) return 3;
  out = "";
  if (!gDoc[key].isNull()) {
    serializeJson(gDoc[key], out);
    return 0;
  }
  // defaults
  if (!strcmp(key, "name")) out = String("\"") + DEFAULT_NAME + "\"";
  else if (!strcmp(key, "mgauge_compat")) out = MGAUGE_COMPAT_DEFAULT ? "true" : "false";
  else if (!strcmp(key, "alerts")) out = "[]";
  else if (!strcmp(key, "shift")) out = "{\"rpm\":[]}";
  return 0;
}

uint8_t setJson(const char* key, const char* json, size_t len) {
  if (!knownKey(key)) return 3;
  JsonDocument v;
  if (deserializeJson(v, json, len)) return 2;
  if (!validate(key, v.as<JsonVariantConst>())) return 2;
  gDoc[key] = v.as<JsonVariantConst>();
  apply();
  return save() ? 0 : 5;
}

}  // namespace settings
