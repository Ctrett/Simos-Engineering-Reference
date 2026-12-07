#include "settings.h"
#include <LittleFS.h>
#include "channels_gen.h"
#include "layouts_gen.h"
#include "values.h"

namespace settings {
namespace {
Settings gS;
const char* PATH = "/cfg/settings.json";

void applyUnits() {
  values::units().pressure = gS.pressure;
  values::units().temp = gS.temp;
  values::units().speed = gS.speed;
}

void defaults() {
  gS = Settings();
  const char* order[] = {"boost", "rpm", "temps", "lambda", "timing", "gmeter", "perf", "lap", "status"};
  gS.screenCount = 0;
  for (const char* n : order) snprintf(gS.screens[gS.screenCount++], 32, "/cfg/screens/%s.json", n);
  // default alerts (base units)
  gS.alerts[0] = {halo::CH_OIL_TEMP, 125, 135, false};
  gS.alerts[1] = {halo::CH_COOLANT, 108, 115, false};
  gS.alerts[2] = {halo::CH_IAT, 55, 65, false};
  gS.alerts[3] = {halo::CH_BATT, 12.0f, 11.5f, true};
  gS.alertCount = 4;
}

void installBuiltinScreens() {
  LittleFS.mkdir("/cfg");
  LittleFS.mkdir("/cfg/screens");
  for (int i = 0; i < halo::BUILTIN_LAYOUT_COUNT; i++) {
    char p[48];
    snprintf(p, sizeof p, "/cfg/screens/%s.json", halo::BUILTIN_LAYOUTS[i].name);
    if (LittleFS.exists(p)) continue;
    File f = LittleFS.open(p, "w");
    if (f) {
      f.print(halo::BUILTIN_LAYOUTS[i].json);
      f.close();
    }
  }
}

const char* pressureNames[] = {"psi", "bar", "kpa"};
const char* tempNames[] = {"f", "c"};
const char* speedNames[] = {"mph", "kmh"};
const char* roleNames[] = {"auto", "leader", "follower"};
int indexIn(const char* s, const char* const* list, int n) {
  for (int i = 0; i < n; i++)
    if (s && !strcmp(s, list[i])) return i;
  return -1;
}
}  // namespace

Settings& get() { return gS; }

bool setKey(const char* key, JsonVariantConst v) {
  if (!strcmp(key, "name")) {
    if (!v.is<const char*>()) return false;
    strlcpy(gS.name, v.as<const char*>(), sizeof gS.name);
  } else if (!strcmp(key, "units")) {
    int p = indexIn(v["pressure"] | "", pressureNames, 3), t = indexIn(v["temp"] | "", tempNames, 2),
        s = indexIn(v["speed"] | "", speedNames, 2);
    if (p >= 0) gS.pressure = p;
    if (t >= 0) gS.temp = t;
    if (s >= 0) gS.speed = s;
    applyUnits();
  } else if (!strcmp(key, "screens")) {
    if (!v.is<JsonArrayConst>()) return false;
    int n = 0;
    for (JsonVariantConst e : v.as<JsonArrayConst>()) {
      if (n >= MAX_SCREENS || !e.is<const char*>()) break;
      strlcpy(gS.screens[n++], e.as<const char*>(), 32);
    }
    if (!n) return false;
    gS.screenCount = n;
  } else if (!strcmp(key, "link_group")) {
    gS.linkGroup = constrain(v.as<int>(), 0, 8);
  } else if (!strcmp(key, "brightness")) {
    if (!v.is<int>()) return false;
    gS.brightness = constrain(v.as<int>(), 0, 255);
  } else if (!strcmp(key, "auto_dim")) {
    if (!v.is<bool>()) return false;
    gS.autoDim = v.as<bool>();
  } else if (!strcmp(key, "screen_off_s")) {
    gS.screenOffS = v.as<int>();
  } else if (!strcmp(key, "alerts")) {
    if (!v.is<JsonArrayConst>()) return false;
    int n = 0;
    for (JsonVariantConst a : v.as<JsonArrayConst>()) {
      if (n >= MAX_ALERTS) break;
      const halo::ChannelInfo* c = halo::channelByKey(a["ch"] | "");
      if (!c) continue;
      float w = a["warn"] | NAN, cr = a["crit"] | NAN;
      gS.alerts[n++] = {c->id, w, cr, a["below"] | (!isnan(w) && !isnan(cr) && cr < w)};   // crit < warn = low limit
    }
    gS.alertCount = n;
  } else if (!strcmp(key, "shift")) {
    JsonArrayConst r = v["rpm"];
    for (int i = 0; i < 4 && i < (int)r.size(); i++) gS.shiftRpm[i] = r[i];
  } else if (!strcmp(key, "log")) {
    gS.logHz = constrain((int)(v["hz"] | gS.logHz), 1, 50);
    gS.logAuto = v["auto"] | gS.logAuto;
  } else if (!strcmp(key, "role")) {
    int r = indexIn(v | "", roleNames, 3);
    if (r < 0) return false;
    gS.role = r;
  } else {
    return false;
  }
  return true;
}

void getKey(const char* key, JsonDocument& out) {
  if (!strcmp(key, "name")) out.set(gS.name);
  else if (!strcmp(key, "units")) {
    out["pressure"] = pressureNames[gS.pressure];
    out["temp"] = tempNames[gS.temp];
    out["speed"] = speedNames[gS.speed];
  } else if (!strcmp(key, "screens")) {
    for (int i = 0; i < gS.screenCount; i++) out.add(gS.screens[i]);
  } else if (!strcmp(key, "link_group")) out.set(gS.linkGroup);
  else if (!strcmp(key, "brightness")) out.set(gS.brightness);
  else if (!strcmp(key, "auto_dim")) out.set(gS.autoDim); else if (!strcmp(key, "screen_off_s")) out.set(gS.screenOffS);
  else if (!strcmp(key, "alerts")) {
    for (int i = 0; i < gS.alertCount; i++) {
      JsonObject a = out.add<JsonObject>();
      const halo::ChannelInfo* c = halo::channelById(gS.alerts[i].ch);
      a["ch"] = c ? c->key : "?";
      if (!isnan(gS.alerts[i].warn)) a["warn"] = gS.alerts[i].warn;
      if (!isnan(gS.alerts[i].crit)) a["crit"] = gS.alerts[i].crit;
      if (gS.alerts[i].below) a["below"] = true;
    }
  } else if (!strcmp(key, "shift")) {
    JsonArray r = out["rpm"].to<JsonArray>();
    for (float x : gS.shiftRpm) r.add(x);
  } else if (!strcmp(key, "log")) {
    out["hz"] = gS.logHz;
    out["auto"] = gS.logAuto;
  } else if (!strcmp(key, "role")) out.set(roleNames[gS.role]);
}

static const char* const KEYS[] = {"name", "units", "screens", "link_group", "brightness", "auto_dim", "screen_off_s",
                                   "alerts", "shift", "log", "role"};

bool save() {
  JsonDocument doc;
  for (const char* k : KEYS) {
    JsonDocument v;
    getKey(k, v);
    doc[k] = v;
  }
  File f = LittleFS.open(PATH, "w");
  if (!f) return false;
  serializeJson(doc, f);
  f.close();
  return true;
}

void begin() {
  if (!LittleFS.begin(true)) Serial.println("LittleFS mount failed");
  defaults();
  installBuiltinScreens();
  File f = LittleFS.open(PATH, "r");
  if (f) {
    JsonDocument doc;
    if (!deserializeJson(doc, f)) {
      for (JsonPairConst kv : doc.as<JsonObjectConst>()) setKey(kv.key().c_str(), kv.value());
    }
    f.close();
  } else {
    save();
  }
  applyUnits();
}
}  // namespace settings
