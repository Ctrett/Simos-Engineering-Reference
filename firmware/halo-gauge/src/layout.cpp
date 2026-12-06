#include "layout.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "channels_gen.h"
#include "draw.h"
#include "settings.h"
#include "values.h"

using namespace halo;

namespace layout {
uint8_t shiftLevel = 0;

namespace {
enum Type : uint8_t { W_ARC, W_VALUE, W_UNIT, W_LABEL, W_BAR, W_BARS, W_GRAPH, W_GEAR, W_SHIFT, W_PEAK, W_APP, W_UNKNOWN };
const char* const TYPE_NAMES[] = {"arc", "value", "unit", "label", "bar", "bars", "graph", "gear", "shift", "peak", "app"};
constexpr int MAX_W = 32, GRAPH_N = 120;

struct Widget {
  Type type = W_UNKNOWN;
  uint16_t ch = 0, marker = 0;
  uint16_t chs[8];
  uint8_t nchs = 0;
  int16_t x = CX, y = CY, r = 222, w = 14, h = 10, gap = 18;
  float start = 135, sweep = 270, mn = NAN, mx = NAN, warn = NAN, crit = NAN, ticks = NAN;
  bool labels = false, peak = false, vertical = false;
  int8_t dec = 0, align = 0;
  char font[4] = "m";
  uint16_t color = col::TEXT;
  bool colorSet = false;
  char text[28] = "";
  float seconds = 10;
  float peakVal = NAN;              // base units
  float* hist = nullptr;            // graph samples (display units)
  uint8_t histHead = 0;
  uint32_t histAt = 0;
};

Widget W[MAX_W];
int nW = 0;
char gName[32] = "";
char gApp[12] = "";
char gError[48] = "";

uint16_t chId(const char* key) {
  if (!key) return 0;
  const ChannelInfo* c = channelByKey(key);
  return c ? c->id : 0;
}
const ChannelInfo* info(uint16_t id) { return channelById(id); }

Type typeOf(const char* s) {
  for (int i = 0; i < W_UNKNOWN; i++)
    if (s && !strcmp(s, TYPE_NAMES[i])) return (Type)i;
  return W_UNKNOWN;
}

float disp(uint16_t id, float base) {
  const ChannelInfo* c = info(id);
  return c ? values::toDisplay(c->unit, base) : base;
}
float rangeMin(const Widget& w, uint16_t id) {
  if (!isnan(w.mn)) return w.mn;
  const ChannelInfo* c = info(id);
  return c && !isnan(c->min) ? disp(id, c->min) : 0;
}
float rangeMax(const Widget& w, uint16_t id) {
  if (!isnan(w.mx)) return w.mx;
  const ChannelInfo* c = info(id);
  return c && !isnan(c->max) ? disp(id, c->max) : 100;
}
// warning level of a channel value: widget limits first, then the alert settings
uint8_t level(const Widget& w, uint16_t id, float dispVal) {
  if (isnan(dispVal)) return 0;
  if (!isnan(w.crit) && dispVal >= w.crit) return 2;
  if (!isnan(w.warn) && dispVal >= w.warn) return 1;
  if (!isnan(w.warn) || !isnan(w.crit)) return 0;
  const settings::Settings& s = settings::get();
  float base = values::get(id);
  for (int i = 0; i < s.alertCount; i++) {
    const settings::Alert& a = s.alerts[i];
    if (a.ch != id) continue;
    auto past = [&](float lim) { return !isnan(lim) && (a.below ? base <= lim : base >= lim); };
    if (past(a.crit)) return 2;
    if (past(a.warn)) return 1;
  }
  return 0;
}
uint16_t levelColor(uint8_t l, uint16_t normal) { return l == 2 ? col::CRIT : l == 1 ? col::WARN : normal; }
float warnStart(const Widget& w, uint16_t id) {
  if (!isnan(w.warn)) return w.warn;
  const settings::Settings& s = settings::get();
  for (int i = 0; i < s.alertCount; i++)
    if (s.alerts[i].ch == id && !s.alerts[i].below && !isnan(s.alerts[i].warn)) return disp(id, s.alerts[i].warn);
  return NAN;
}

float angleOf(const Widget& w, float v, float lo, float hi) {
  return w.start + w.sweep * constrain((v - lo) / (hi - lo), 0.0f, 1.0f);
}

void drawArc(Widget& w) {
  float lo = rangeMin(w, w.ch), hi = rangeMax(w, w.ch);
  if (hi <= lo) return;
  int r2 = w.r, r1 = w.r - w.w;
  float ws = warnStart(w, w.ch);
  if (!isnan(ws) && ws < hi) arc(r2 - 2, r2 + 6, angleOf(w, ws, lo, hi), w.start + w.sweep, RGB565(90, 12, 12));
  arc(r1, r2, w.start, w.start + w.sweep, col::DIM);
  float step = w.ticks;
  if (isnan(step) || step <= 0) {   // ~6-10 major ticks
    float raw = (hi - lo) / 6, mag = powf(10, floorf(log10f(raw)));
    step = raw / mag < 2 ? 2 * mag : raw / mag < 5 ? 5 * mag : 10 * mag;
    if ((hi - lo) / step < 4) step /= 2;
  }
  for (float t = ceilf(lo / step - 1e-4f) * step; t <= hi + step * 1e-3f; t += step) {
    float a = angleOf(w, t, lo, hi);
    arc(r1 - 12, r1 - 3, a - 0.8f, a + 0.8f, col::TICK);
    if (!w.labels) continue;
    char s[10];
    float lv = t;
    if (w.ch == CH_RPM && hi > 1000) lv = t / 1000;   // rpm labels in thousands
    snprintf(s, sizeof s, "%g", roundf(lv * 100) / 100);
    float rr = r1 - 30, rad = a * DEG_TO_RAD;
    textAt(s, CX + (int)(rr * cosf(rad)), CY + (int)(rr * sinf(rad)) + 6, u8g2_font_helvB10_tr, col::SUB);
  }
  if (w.marker) {
    float m = disp(w.marker, values::get(w.marker));
    if (!isnan(m)) {
      float a = angleOf(w, m, lo, hi);
      arc(r1 - 4, r2 + 4, a - 1.0f, a + 1.0f, col::TEXT);
    }
  }
  float base = values::get(w.ch);
  if (w.peak && !isnan(base) && (isnan(w.peakVal) || base > w.peakVal)) w.peakVal = base;
  if (w.peak && !isnan(w.peakVal)) {
    float a = angleOf(w, disp(w.ch, w.peakVal), lo, hi);
    arc(r1 - 4, r2 + 4, a - 1.0f, a + 1.0f, col::WARN);
  }
  float v = disp(w.ch, base);
  if (isnan(v)) return;
  float a = angleOf(w, v, lo, hi);
  arc(r1, r2, w.start, a, levelColor(level(w, w.ch, v), w.colorSet ? w.color : col::ACCENT));
  arc(r1 - 6, r2 + 8, a - 1.5f, a + 1.5f, col::TEXT);
}

void drawValue(Widget& w) {
  float v = disp(w.ch, values::get(w.ch));
  char s[16];
  fmt(s, sizeof s, v, w.dec);
  textAt(s, w.x, w.y, fontFor(w.font, true), levelColor(level(w, w.ch, v), w.color), w.align);
}

void drawPeak(Widget& w) {
  float base = values::get(w.ch);
  if (!isnan(base) && (isnan(w.peakVal) || base > w.peakVal)) w.peakVal = base;
  char s[16], t[24];
  fmt(s, sizeof s, isnan(w.peakVal) ? NAN : disp(w.ch, w.peakVal), w.dec);
  snprintf(t, sizeof t, "PK %s", s);
  textAt(t, w.x, w.y, fontFor(w.font, false), w.colorSet ? w.color : col::WARN, w.align);
}

void drawBar(Widget& w) {
  float lo = rangeMin(w, w.ch), hi = rangeMax(w, w.ch);
  float v = disp(w.ch, values::get(w.ch));
  uint16_t c = levelColor(level(w, w.ch, v), w.colorSet ? w.color : col::OK);
  float t = isnan(v) ? NAN : (v - lo) / (hi - lo);
  if (!w.vertical) {
    hbar(w.x, w.y, w.w, w.h, t, c);
  } else {
    gfx->fillRoundRect(w.x, w.y, w.w, w.h, 6, col::DIM);
    if (!isnan(t)) {
      int hh = (int)(w.h * constrain(t, 0.0f, 1.0f));
      if (hh) gfx->fillRoundRect(w.x, w.y + w.h - hh, w.w, hh, 6, c);
    }
  }
}

void drawBars(Widget& w) {
  float lo = isnan(w.mn) ? 0 : w.mn, hi = isnan(w.mx) ? 6 : w.mx;
  char s[12];
  for (int i = 0; i < w.nchs; i++) {
    int x = w.x + i * (w.w + w.gap);
    float raw = values::get(w.chs[i]);
    float v = isnan(raw) ? NAN : fabsf(disp(w.chs[i], raw));   // bars show magnitude (knock pull is negative)
    uint16_t c = isnan(v) ? col::SUB
                 : (!isnan(w.warn) && v >= w.warn) ? col::CRIT
                 : v > (hi - lo) * 0.08f ? col::WARN : col::OK;
    gfx->fillRoundRect(x, w.y, w.w, w.h, 6, col::DIM);
    if (!isnan(v)) {
      int hh = (int)(w.h * constrain((v - lo) / (hi - lo), 0.0f, 1.0f));
      if (hh) gfx->fillRoundRect(x, w.y + w.h - hh, w.w, hh, 6, c);
    }
    fmt(s, sizeof s, v, 1);
    textAt(s, x + w.w / 2, w.y + w.h + 25, u8g2_font_helvB12_tr, c);
    snprintf(s, sizeof s, "%d", i + 1);
    textAt(s, x + w.w / 2, w.y + w.h + 48, u8g2_font_helvB12_tr, col::SUB);
  }
}

void drawGraph(Widget& w) {
  if (!w.hist) {
    w.hist = (float*)ps_malloc(GRAPH_N * sizeof(float));
    if (!w.hist) return;
    for (int i = 0; i < GRAPH_N; i++) w.hist[i] = NAN;
  }
  uint32_t now = millis();
  uint32_t step = (uint32_t)(w.seconds * 1000 / GRAPH_N);
  if (now - w.histAt >= step) {
    w.histAt = now;
    w.hist[w.histHead] = disp(w.ch, values::get(w.ch));
    w.histHead = (w.histHead + 1) % GRAPH_N;
  }
  float lo = rangeMin(w, w.ch), hi = rangeMax(w, w.ch);
  gfx->drawRoundRect(w.x, w.y, w.w, w.h, 4, col::DIM);
  int px = -1, py = 0;
  for (int i = 0; i < GRAPH_N; i++) {
    float v = w.hist[(w.histHead + i) % GRAPH_N];
    if (isnan(v)) {
      px = -1;
      continue;
    }
    int x = w.x + i * w.w / GRAPH_N;
    int y = w.y + w.h - 1 - (int)((w.h - 2) * constrain((v - lo) / (hi - lo), 0.0f, 1.0f));
    if (px >= 0) gfx->drawLine(px, py, x, y, w.colorSet ? w.color : col::ACCENT);
    px = x;
    py = y;
  }
}

void drawGear(Widget& w) {
  float g = values::get(CH_GEAR);
  char s[4];
  if (isnan(g)) snprintf(s, sizeof s, "-");
  else if (g < 0.5f) snprintf(s, sizeof s, "N");
  else snprintf(s, sizeof s, "%d", (int)roundf(g));
  textAt(s, w.x, w.y, fontFor(w.font, false), w.colorSet ? w.color : col::WARN, w.align);
}

void drawShift(Widget& w) {
  uint8_t l = shiftLevel;
  if (!l) return;
  if (l >= 4 && (millis() / 80) % 2) return;
  uint16_t c = l == 1 ? col::OK : l == 2 ? col::WARN : col::CRIT;
  arc(w.r - 6, w.r + 2, 0, 360, c);
}

Widget parseWidget(JsonObjectConst o) {
  Widget w;
  w.type = typeOf(o["type"] | "");
  w.ch = chId(o["ch"] | (const char*)nullptr);
  w.marker = chId(o["marker"] | (const char*)nullptr);
  JsonArrayConst chs = o["chs"];
  for (JsonVariantConst c : chs)
    if (w.nchs < 8) w.chs[w.nchs++] = chId(c | "");
  w.x = o["x"] | CX;
  w.y = o["y"] | CY;
  w.r = o["r"] | 222;
  w.w = o["w"] | (w.type == W_ARC ? 14 : 100);
  w.h = o["h"] | 10;
  w.gap = o["gap"] | 18;
  w.start = o["start"] | 135.0f;
  w.sweep = o["sweep"] | 270.0f;
  w.mn = o["min"] | NAN;
  w.mx = o["max"] | NAN;
  w.warn = o["warn"] | NAN;
  w.crit = o["crit"] | NAN;
  w.ticks = o["ticks"] | NAN;
  w.labels = o["labels"] | false;
  w.peak = o["peak"] | false;
  w.vertical = o["vertical"] | false;
  w.dec = o["dec"] | 0;
  const char* al = o["align"] | "c";
  w.align = al[0] == 'l' ? -1 : al[0] == 'r' ? 1 : 0;
  strlcpy(w.font, o["font"] | "m", sizeof w.font);
  const char* c = o["color"] | (const char*)nullptr;
  w.colorSet = c != nullptr;
  w.color = col::parse(c, col::TEXT);
  strlcpy(w.text, o["text"] | (o["app"] | ""), sizeof w.text);
  w.seconds = o["seconds"] | 10.0f;
  return w;
}

void clear() {
  for (int i = 0; i < nW; i++) free(W[i].hist);
  nW = 0;
  gApp[0] = 0;
  gError[0] = 0;
}
}  // namespace

bool load(const char* path) {
  clear();
  strlcpy(gName, path, sizeof gName);
  File f = LittleFS.open(path, "r");
  if (!f) {
    snprintf(gError, sizeof gError, "Missing %s", path);
    return false;
  }
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, f);
  f.close();
  if (e) {
    snprintf(gError, sizeof gError, "Bad layout: %s", e.c_str());
    return false;
  }
  strlcpy(gName, doc["name"] | path, sizeof gName);
  for (JsonObjectConst o : doc["widgets"].as<JsonArrayConst>()) {
    if (nW >= MAX_W) break;
    Widget w = parseWidget(o);
    if (w.type == W_UNKNOWN) continue;   // newer widget type: skip
    if (w.type == W_APP) strlcpy(gApp, w.text, sizeof gApp);
    W[nW++] = w;
  }
  return true;
}

void draw() {
  if (gError[0]) {
    textC(gError, CY, u8g2_font_helvB14_tr, col::CRIT);
    return;
  }
  if (gApp[0]) {
    drawApp(gApp);
    return;
  }
  for (int i = 0; i < nW; i++) {
    Widget& w = W[i];
    switch (w.type) {
      case W_ARC: drawArc(w); break;
      case W_VALUE: drawValue(w); break;
      case W_UNIT: {
        const ChannelInfo* c = info(w.ch);
        textAt(c ? values::unitLabel(c->unit) : "", w.x, w.y, fontFor(w.font, false), w.colorSet ? w.color : col::SUB, w.align);
        break;
      }
      case W_LABEL: textAt(w.text, w.x, w.y, fontFor(w.font, false), w.color, w.align); break;
      case W_BAR: drawBar(w); break;
      case W_BARS: drawBars(w); break;
      case W_GRAPH: drawGraph(w); break;
      case W_GEAR: drawGear(w); break;
      case W_SHIFT: drawShift(w); break;
      case W_PEAK: drawPeak(w); break;
      default: break;
    }
  }
}

const char* name() { return gName; }
const char* app() { return gApp[0] ? gApp : nullptr; }

int channels(uint16_t* out, int max) {
  int n = 0;
  auto add = [&](uint16_t id) {
    if (!id || id >= 0x3000) return;   // GPS/IMU/timing come from the leader, not the hub
    for (int i = 0; i < n; i++)
      if (out[i] == id) return;
    if (n < max) out[n++] = id;
  };
  auto addExpanded = [&](uint16_t id) {
    switch (id) {
      case CH_BOOST: add(CH_MAP); add(CH_BARO); break;
      case CH_BOOST_TARGET: add(CH_MAP_TARGET); add(CH_BARO); break;
      case CH_KNOCK_MAX: add(CH_KNOCK1); add(CH_KNOCK2); add(CH_KNOCK3); add(CH_KNOCK4); break;
      case CH_AFR: add(CH_LAMBDA); break;
      default: add(id);
    }
  };
  add(CH_RPM);
  for (int i = 0; i < nW; i++) {
    addExpanded(W[i].ch);
    addExpanded(W[i].marker);
    for (int j = 0; j < W[i].nchs; j++) addExpanded(W[i].chs[j]);
    if (W[i].type == W_GEAR) add(CH_GEAR);
  }
  if (gApp[0] && !strcmp(gApp, "status")) add(CH_BATT);
  if (gApp[0] && !strcmp(gApp, "perf")) add(CH_SPEED);
  return n;
}

void resetPeaks() {
  for (int i = 0; i < nW; i++) W[i].peakVal = NAN;
}
}  // namespace layout
