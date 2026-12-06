// Dash gauge for the Waveshare ESP32-S3-Touch-AMOLED-1.75 (-G GPS version recommended).
//
// Gauges for a Simos 18 car (data from the mgauge-bridge dongle over ESP-NOW, or polled
// directly through a Macchina A0), CSV datalogging to microSD, GPS performance timer
// (0-60, 60-130, 1/8 and 1/4 mile) and a lap timer with live delta.
//
// Touch: tap = next screen. Hold 1 s = screen action (reset peaks, zero G, set lap line).
// On the performance screen, hold 3 s to clear best times.
#include <Arduino.h>
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include <U8g2lib.h>
#include "SensorQMI8658.hpp"
#include "TouchDrvCSTXXX.hpp"

#include "config.h"
#include "gps.h"
#include "logger.h"
#include "perf.h"
#include "pids.h"
#include "source.h"

#if !SOURCE_ESPNOW && !SOURCE_A0_BLE
#error "Build env:espnow or env:a0_ble"
#endif

// ---------------- Board pins (Waveshare HARDWARE_REFERENCE.md) ----------------
#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 38
#define LCD_CS 12
#define LCD_RESET 39
#define LCD_W 466
#define LCD_H 466
#define IIC_SDA 15
#define IIC_SCL 14
#define TP_INT 11
#define TP_RESET 40

Arduino_DataBus* bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
Arduino_CO5300* panel = new Arduino_CO5300(bus, LCD_RESET, 0, LCD_W, LCD_H, 6, 0, 0, 0);
Arduino_Canvas* gfx = new Arduino_Canvas(LCD_W, LCD_H, panel);

SensorQMI8658 imu;
TouchDrvCST92xx touch;
bool imuOk = false, touchOk = false;

constexpr int CX = LCD_W / 2, CY = LCD_H / 2;

enum ScreenId { S_BOOST, S_TEMPS, S_TIMING, S_LAMBDA, S_RPM, S_G, S_PERF, S_LAP, S_STATUS, S_COUNT };
const int ORDER[] = SCREEN_ORDER;
constexpr int NUM_SCREENS = sizeof(ORDER) / sizeof(ORDER[0]);
int page = 0;
inline int screenId() { return ORDER[page]; }

// colours
const uint16_t C_BG = RGB565_BLACK;
const uint16_t C_DIM = RGB565(38, 38, 46);
const uint16_t C_TICK = RGB565(90, 90, 104);
const uint16_t C_TXT = RGB565_WHITE;
const uint16_t C_SUB = RGB565(150, 150, 162);
const uint16_t C_ACC = RGB565(0, 170, 255);
const uint16_t C_OK = RGB565(0, 210, 120);
const uint16_t C_WARN = RGB565(255, 170, 0);
const uint16_t C_BAD = RGB565(255, 40, 40);

// ======================= values =======================
static inline float val(PidId p) { return PIDS[p].value; }
bool dataFresh() { return source::lastDataAt() && millis() - source::lastDataAt() < DATA_STALE_MS; }
float v(PidId p) { return dataFresh() ? PIDS[p].value : NAN; }   // NAN when stale

float boostKpa() {
  float m = v(P_MAP);
  if (isnan(m)) return NAN;
  float amb = isnan(v(P_AMB_PRESS)) ? 101.3f : v(P_AMB_PRESS);
  return m - amb;
}
float boostDisp(float kpa) { return UNITS_PSI ? kpa * 0.1450377f : kpa / 100.0f; }
float tempDisp(float c) { return UNITS_FAHRENHEIT ? c * 1.8f + 32.0f : c; }
float speedDisp(float kmh) { return UNITS_MPH ? kmh / 1.609344f : kmh; }
const char* speedUnit() { return UNITS_MPH ? "mph" : "km/h"; }
bool engineRunning() { return !isnan(v(P_RPM)) && v(P_RPM) > 300; }

// display smoothing so needles glide instead of jumping between updates
struct Smooth {
  float s = NAN;
  float step(float target, float k = 0.35f) {
    if (isnan(target)) return s = NAN;
    s = isnan(s) ? target : s + (target - s) * k;
    return s;
  }
};
Smooth smBoost, smRpm, smLam;

float peakBoost = NAN;
float gLat = 0, gLong = 0, gZeroX = 0, gZeroZ = 0, peakGLat = 0, peakGAcc = 0, peakGBrake = 0;
constexpr int TRAIL_N = 40;
int8_t trailX[TRAIL_N], trailY[TRAIL_N];
int trailHead = 0;

char toast[48] = "";
uint32_t toastUntil = 0;
void showToast(const char* s) {
  strncpy(toast, s, sizeof toast - 1);
  toastUntil = millis() + 2500;
}

// ======================= IMU =======================
void readImu() {
  if (!imuOk || !imu.getDataReady()) return;
  float x, y, z;
  if (!imu.getAccelerometer(x, y, z)) return;
  // Screen mounted roughly upright facing the driver: X = lateral, Z = fore/aft.
  const float a = 0.15f;
  gLat = gLat * (1 - a) + (x - gZeroX) * a;
  gLong = gLong * (1 - a) + (z - gZeroZ) * a;
  peakGLat = max(peakGLat, fabsf(gLat));
  peakGAcc = max(peakGAcc, gLong);
  peakGBrake = max(peakGBrake, -gLong);
}

void zeroImu() {
  float x, y, z, sx = 0, sz = 0;
  int n = 0;
  for (int i = 0; i < 50; i++) {
    if (imu.getAccelerometer(x, y, z)) { sx += x; sz += z; n++; }
    delay(4);
  }
  if (n) { gZeroX = sx / n; gZeroZ = sz / n; }
  gLat = gLong = peakGLat = peakGAcc = peakGBrake = 0;
}

// ======================= drawing helpers =======================
void textAt(const char* s, int x, int y, const uint8_t* font, uint16_t color, int align = 0) {
  gfx->setFont(font);
  gfx->setTextColor(color);
  int16_t x1, y1;
  uint16_t w, h;
  gfx->getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  int px = align == 0 ? x - (int)w / 2 - x1 : (align < 0 ? x - x1 : x - (int)w - x1);
  gfx->setCursor(px, y);
  gfx->print(s);
}
void textC(const char* s, int y, const uint8_t* font, uint16_t color) { textAt(s, CX, y, font, color, 0); }

void fmt(char* b, size_t n, float x, int decimals) {
  if (isnan(x)) snprintf(b, n, "--");
  else snprintf(b, n, "%.*f", decimals, x);
}
void fmtLap(char* b, size_t n, float t, int decimals) {
  if (isnan(t)) { snprintf(b, n, "-:--"); return; }
  int m = (int)(t / 60);
  snprintf(b, n, "%d:%0*.*f", m, decimals ? 3 + decimals : 2, decimals, t - m * 60);
}

// arc in degrees, 0 = 3 o'clock, clockwise; handles wrapping past 360
void arc(int r1, int r2, float a0, float a1, uint16_t c) {
  if (a1 <= a0) return;
  while (a0 >= 360) { a0 -= 360; a1 -= 360; }
  if (a1 > 360) {
    gfx->fillArc(CX, CY, r1, r2, a0, 360, c);
    gfx->fillArc(CX, CY, r1, r2, 0, a1 - 360, c);
  } else {
    gfx->fillArc(CX, CY, r1, r2, a0, a1, c);
  }
}

// 270° dial from 135° (7:30) to 405° (4:30) with major ticks and labels
constexpr float ARC0 = 135, SWEEP = 270;
float angleOf(float x, float lo, float hi) { return ARC0 + SWEEP * constrain((x - lo) / (hi - lo), 0.0f, 1.0f); }

void dial(float x, float lo, float hi, float warn, uint16_t col, float major, float labelScale) {
  // red zone
  if (warn < hi) arc(214, 222, angleOf(warn, lo, hi), ARC0 + SWEEP, RGB565(90, 12, 12));
  arc(200, 214, ARC0, ARC0 + SWEEP, C_DIM);
  // ticks + labels
  for (float t = ceilf(lo / major) * major; t <= hi + 0.001f; t += major) {
    float a = angleOf(t, lo, hi);
    arc(188, 197, a - 0.8f, a + 0.8f, C_TICK);
    char s[8];
    snprintf(s, sizeof s, "%g", roundf(t * labelScale * 10) / 10);
    float r = 170, rad = a * DEG_TO_RAD;
    textAt(s, CX + (int)(r * cosf(rad)), CY + (int)(r * sinf(rad)) + 6, u8g2_font_helvB10_tr, C_SUB);
  }
  if (isnan(x)) return;
  float a = angleOf(x, lo, hi);
  arc(200, 214, ARC0, a, x >= warn ? C_BAD : col);
  arc(194, 222, a - 1.5f, a + 1.5f, C_TXT);   // needle cap
}
void marker(float x, float lo, float hi, uint16_t c) {
  if (isnan(x)) return;
  float a = angleOf(x, lo, hi);
  arc(196, 226, a - 1.0f, a + 1.0f, c);
}

void hbar(int x, int y, int w, int h, float t, uint16_t c) {
  gfx->fillRoundRect(x, y, w, h, h / 2, C_DIM);
  if (!isnan(t)) gfx->fillRoundRect(x, y, max(h, (int)(w * constrain(t, 0.0f, 1.0f))), h, h / 2, c);
}

// ======================= screens =======================
void screenBoost() {
  float k = UNITS_PSI ? 1.0f : 1 / 14.5038f;
  float lo = BOOST_MIN_PSI * k, hi = BOOST_MAX_PSI * k, warn = BOOST_WARN_PSI * k;
  float b = boostKpa();
  float bd = smBoost.step(isnan(b) ? NAN : boostDisp(b));
  dial(bd, lo, hi, warn, C_ACC, UNITS_PSI ? 5 : 0.5f, 1);
  float amb = isnan(v(P_AMB_PRESS)) ? 101.3f : v(P_AMB_PRESS);
  float sp = isnan(v(P_MAP_SP)) ? NAN : boostDisp(v(P_MAP_SP) - amb);
  marker(sp, lo, hi, C_TXT);
  if (!isnan(peakBoost)) marker(boostDisp(peakBoost), lo, hi, C_WARN);
  char s[16], t[24];
  textC("BOOST", 150, u8g2_font_helvB18_tr, C_ACC);
  fmt(s, sizeof s, bd, 1);
  textC(s, 275, u8g2_font_logisoso78_tn, !isnan(bd) && bd >= warn ? C_BAD : C_TXT);
  textC(UNITS_PSI ? "psi" : "bar", 312, u8g2_font_helvB18_tr, C_SUB);
  fmt(s, sizeof s, sp, 1);
  snprintf(t, sizeof t, "TGT %s", s);
  textAt(t, CX - 62, 362, u8g2_font_helvB14_tr, C_SUB);
  fmt(s, sizeof s, isnan(peakBoost) ? NAN : boostDisp(peakBoost), 1);
  snprintf(t, sizeof t, "PK %s", s);
  textAt(t, CX + 62, 362, u8g2_font_helvB14_tr, C_WARN);
  fmt(s, sizeof s, v(P_WASTEGATE), 0);
  snprintf(t, sizeof t, "WG %s%%", s);
  textC(t, 392, u8g2_font_helvB12_tr, C_SUB);
}

void screenRpm() {
  float r = smRpm.step(v(P_RPM), 0.5f);
  bool shift = !isnan(r) && r >= SHIFT_RPM;
  if (shift && (millis() / 80) % 2) gfx->fillScreen(RGB565(120, 0, 0));
  dial(r, 0, RPM_MAX, SHIFT_RPM, C_ACC, 1000, 0.001f);
  char s[16], t[24];
  textC("RPM", 150, u8g2_font_helvB18_tr, C_ACC);
  fmt(s, sizeof s, isnan(r) ? NAN : roundf(r / 10) * 10, 0);
  textC(s, 262, u8g2_font_logisoso62_tn, C_TXT);
  float g = v(P_GEAR);
  if (isnan(g) || g < 1 || g > 8) snprintf(s, sizeof s, "-");
  else snprintf(s, sizeof s, "%d", (int)g);
  textC(s, 345, u8g2_font_logisoso42_tn, C_WARN);
  const gps::Fix& f = gps::fix();
  float spd = f.valid ? f.speedKmh : v(P_SPEED);
  fmt(s, sizeof s, isnan(spd) ? NAN : speedDisp(spd), 0);
  snprintf(t, sizeof t, "%s %s", s, speedUnit());
  textC(t, 385, u8g2_font_helvB14_tr, C_SUB);
}

void tempRow(const char* label, PidId pid, float warnC, float maxC, int y) {
  float c = v(pid);
  float d = isnan(c) ? NAN : tempDisp(c);
  uint16_t col = isnan(c) ? C_SUB : (c >= warnC ? C_BAD : (c < 60 && pid != P_IAT ? C_ACC : C_OK));
  char s[16];
  fmt(s, sizeof s, d, 0);
  textAt(label, 95, y, u8g2_font_helvB18_tr, C_SUB, -1);
  textAt(s, 371, y + 4, u8g2_font_logisoso42_tn, col, 1);
  hbar(95, y + 16, 276, 10, isnan(c) ? NAN : c / maxC, col);
}

void screenTemps() {
  textC(UNITS_FAHRENHEIT ? "TEMPS  \xb0" "F" : "TEMPS  \xb0" "C", 92, u8g2_font_helvB18_tf, C_ACC);
  tempRow("OIL", P_OIL, OIL_WARN_C, 150, 165);
  tempRow("COOLANT", P_COOLANT, COOLANT_WARN_C, 130, 260);
  tempRow("IAT", P_IAT, IAT_WARN_C, 80, 355);
}

void screenTiming() {
  char s[16];
  textC("TIMING", 100, u8g2_font_helvB18_tr, C_ACC);
  fmt(s, sizeof s, v(P_IGN), 1);
  textC(s, 200, u8g2_font_logisoso62_tn, C_TXT);
  textC("deg avg", 232, u8g2_font_helvB14_tr, C_SUB);
  textC("KNOCK PULL / CYL", 275, u8g2_font_helvB14_tr, C_SUB);
  const PidId k[4] = {P_KNOCK1, P_KNOCK2, P_KNOCK3, P_KNOCK4};
  for (int i = 0; i < 4; i++) {
    int x = 118 + i * 62;
    float kv = v(k[i]);
    float pull = isnan(kv) ? NAN : fabsf(kv);
    uint16_t col = isnan(kv) ? C_SUB : (pull >= KNOCK_WARN_DEG ? C_BAD : (pull > 0.5f ? C_WARN : C_OK));
    int h = isnan(pull) ? 0 : (int)(80 * constrain(pull / 6.0f, 0.0f, 1.0f));
    gfx->fillRoundRect(x, 290, 44, 80, 6, C_DIM);
    if (h) gfx->fillRoundRect(x, 370 - h, 44, h, 6, col);
    fmt(s, sizeof s, pull, 1);
    textAt(s, x + 22, 395, u8g2_font_helvB12_tr, col);
    snprintf(s, sizeof s, "%d", i + 1);
    textAt(s, x + 22, 418, u8g2_font_helvB12_tr, C_SUB);
  }
}

void screenLambda() {
  float lam = smLam.step(isnan(v(P_AFR)) ? NAN : v(P_AFR) / 14.7f, 0.5f);
  float tgt = isnan(v(P_AFR_SP)) ? NAN : v(P_AFR_SP) / 14.7f;
  bool lean = !isnan(lam) && lam > 1.05f && boostKpa() > 20;
  dial(lam, 0.7f, 1.3f, 99, lean ? C_BAD : C_ACC, 0.1f, 1);
  marker(tgt, 0.7f, 1.3f, C_TXT);
  char s[16], t[24];
  textC("LAMBDA", 150, u8g2_font_helvB18_tr, C_ACC);
  fmt(s, sizeof s, lam, 2);
  textC(s, 275, u8g2_font_logisoso78_tn, lean ? C_BAD : C_TXT);
  fmt(s, sizeof s, tgt, 2);
  snprintf(t, sizeof t, "TARGET %s", s);
  textC(t, 325, u8g2_font_helvB14_tr, C_SUB);
  fmt(s, sizeof s, v(P_AFR), 1);
  snprintf(t, sizeof t, "AFR %s", s);
  textC(t, 358, u8g2_font_helvB14_tr, C_SUB);
}

void screenG() {
  const int R = 170;
  gfx->drawCircle(CX, CY, R, C_DIM);
  gfx->drawCircle(CX, CY, R / 2, C_DIM);
  gfx->drawFastHLine(CX - R, CY, 2 * R, C_DIM);
  gfx->drawFastVLine(CX, CY - R, 2 * R, C_DIM);
  if (!imuOk) {
    textC("IMU not found", CY, u8g2_font_helvB18_tr, C_BAD);
    return;
  }
  int dx = (int)(R * constrain(gLat / G_MAX, -1.0f, 1.0f));
  int dy = (int)(-R * constrain(gLong / G_MAX, -1.0f, 1.0f));
  for (int i = 0; i < TRAIL_N; i++) {
    int j = (trailHead + i) % TRAIL_N;
    uint8_t c = 20 + i * 2;
    gfx->fillCircle(CX + trailX[j] * R / 100, CY + trailY[j] * R / 100, 4, RGB565(0, c, c * 2));
  }
  trailX[trailHead] = dx * 100 / R;
  trailY[trailHead] = dy * 100 / R;
  trailHead = (trailHead + 1) % TRAIL_N;
  gfx->fillCircle(CX + dx, CY + dy, 16, C_ACC);
  char s[48];
  snprintf(s, sizeof s, "%.2f g", sqrtf(gLat * gLat + gLong * gLong));
  textC(s, 100, u8g2_font_helvB18_tr, C_TXT);
  snprintf(s, sizeof s, "LAT %.2f  ACC %.2f  BRK %.2f", peakGLat, peakGAcc, peakGBrake);
  textC(s, 395, u8g2_font_helvB12_tr, C_WARN);
}

void perfRow(int y, perf::Run r, const char* label) {
  perf::Result l = perf::last(r), b = perf::best(r);
  char s[24], t[16];
  textAt(label, 88, y, u8g2_font_helvB14_tr, C_SUB, -1);
  if (l.have) {
    if (l.trapKmh > 0) snprintf(s, sizeof s, "%.2f @%.0f", l.t, speedDisp(l.trapKmh));
    else snprintf(s, sizeof s, "%.2f", l.t);
  } else snprintf(s, sizeof s, "--");
  textAt(s, 318, y, u8g2_font_helvB14_tr, l.have ? C_TXT : C_DIM, 1);
  if (b.have) snprintf(t, sizeof t, "%.2f", b.t);
  else snprintf(t, sizeof t, "-");
  textAt(t, 380, y, u8g2_font_helvB14_tr, C_WARN, 1);
}

void screenPerf() {
  const gps::Fix& f = gps::fix();
  const char* st = "";
  uint16_t stc = C_SUB;
  switch (perf::state()) {
    case perf::State::NoFix: st = gps::present() ? "WAITING FOR GPS FIX" : "NO GPS"; stc = C_WARN; break;
    case perf::State::NeedStop: st = "STOP TO ARM"; break;
    case perf::State::Armed: st = "READY - LAUNCH!"; stc = C_OK; break;
    case perf::State::Running: st = "RUNNING"; stc = C_ACC; break;
    case perf::State::Done: st = "DONE - STOP TO ARM"; break;
  }
  textC(st, 92, u8g2_font_helvB14_tr, stc);
  char s[24];
  if (perf::state() == perf::State::Running) {
    snprintf(s, sizeof s, "%.1f", perf::elapsed());
    textC(s, 180, u8g2_font_logisoso62_tn, C_ACC);
    fmt(s, sizeof s, f.valid ? speedDisp(f.speedKmh) : NAN, 0);
    char t[24];
    snprintf(t, sizeof t, "%s %s", s, speedUnit());
    textC(t, 212, u8g2_font_helvB14_tr, C_SUB);
  } else {
    fmt(s, sizeof s, f.valid ? speedDisp(f.speedKmh) : NAN, 0);
    textC(s, 180, u8g2_font_logisoso62_tn, C_TXT);
    textC(speedUnit(), 212, u8g2_font_helvB14_tr, C_SUB);
  }
  textAt("LAST", 318, 240, u8g2_font_helvB10_tr, C_SUB, 1);
  textAt("BEST", 380, 240, u8g2_font_helvB10_tr, C_WARN, 1);
  if (UNITS_MPH) {
    perfRow(268, perf::R_0_30MPH, "0-30");
    perfRow(298, perf::R_0_60MPH, "0-60");
  } else {
    perfRow(268, perf::R_0_100KMH, "0-100");
    perfRow(298, perf::R_0_60MPH, "0-60 mph");
  }
  perfRow(328, perf::R_60_130MPH, UNITS_MPH ? "60-130" : "97-209");
  perfRow(358, perf::R_EIGHTH, "1/8 mi");
  perfRow(388, perf::R_QUARTER, "1/4 mi");
}

void screenLap() {
  char s[24], t[32];
  if (!perf::hasLine()) {
    textC("LAP TIMER", 130, u8g2_font_helvB18_tr, C_ACC);
    textC("Hold the screen while", 210, u8g2_font_helvB14_tr, C_TXT);
    textC("driving over your", 240, u8g2_font_helvB14_tr, C_TXT);
    textC("start/finish line", 270, u8g2_font_helvB14_tr, C_TXT);
    textC(gps::fix().valid ? "GPS OK" : "Waiting for GPS fix", 330, u8g2_font_helvB14_tr,
          gps::fix().valid ? C_OK : C_WARN);
    return;
  }
  snprintf(t, sizeof t, perf::lapRunning() ? "LAP %d" : "CROSS THE LINE", perf::lapCount() + 1);
  textC(t, 105, u8g2_font_helvB18_tr, C_ACC);
  fmtLap(s, sizeof s, perf::lapRunning() ? perf::lapCurrent() : NAN, 1);
  textC(s, 205, u8g2_font_logisoso62_tn, C_TXT);
  float d = perf::lapDelta();
  if (!isnan(d)) {
    snprintf(s, sizeof s, "%+.2f", d);
    textC(s, 275, u8g2_font_logisoso42_tn, d <= 0 ? C_OK : C_BAD);
  }
  fmtLap(s, sizeof s, perf::lapLast(), 2);
  snprintf(t, sizeof t, "LAST  %s", s);
  textC(t, 330, u8g2_font_helvB18_tr, C_TXT);
  fmtLap(s, sizeof s, perf::lapBestTime(), 2);
  snprintf(t, sizeof t, "BEST  %s", s);
  textC(t, 365, u8g2_font_helvB18_tr, C_WARN);
}

uint32_t pktRate = 0;
void screenStatus() {
  char s[64];
  textC("STATUS", 85, u8g2_font_helvB18_tr, C_ACC);
  const char* st = source::status();
  snprintf(s, sizeof s, "%s", source::name());
  textC(s, 130, u8g2_font_helvB12_tr, C_SUB);
  snprintf(s, sizeof s, "%s  (%lu/s)", st ? st : "ECU data OK", (unsigned long)pktRate);
  textC(s, 155, u8g2_font_helvB14_tr, st ? C_WARN : C_OK);
  const gps::Fix& f = gps::fix();
  snprintf(s, sizeof s, "GPS %s  %s  %u sats", gps::via(), f.valid ? "FIX" : "no fix", f.sats);
  textC(s, 200, u8g2_font_helvB14_tr, f.valid ? C_OK : C_WARN);
  snprintf(s, sizeof s, "%.1f Hz   HDOP %.1f", gps::rateHz(), f.hdop);
  textC(s, 225, u8g2_font_helvB14_tr, C_SUB);
  if (!logger::cardOk()) snprintf(s, sizeof s, "microSD: none");
  else if (logger::recording()) snprintf(s, sizeof s, "REC %s  %lu rows", logger::file() + 1, (unsigned long)logger::rows());
  else snprintf(s, sizeof s, "microSD ready (last %s)", logger::file());
  textC(s, 270, u8g2_font_helvB14_tr, logger::recording() ? C_BAD : C_SUB);
  snprintf(s, sizeof s, "IMU %s   Touch %s", imuOk ? "OK" : "--", touchOk ? "OK" : "--");
  textC(s, 305, u8g2_font_helvB14_tr, C_SUB);
  char b[12];
  fmt(b, sizeof b, v(P_BATT), 1);
  snprintf(s, sizeof s, "Battery %s V", b);
  textC(s, 340, u8g2_font_helvB14_tr, C_SUB);
}

void overlay() {
  if (screenId() != S_RPM && !isnan(v(P_RPM)) && v(P_RPM) >= SHIFT_RPM) arc(226, 233, 0, 360, C_BAD);
  for (int i = 0; i < NUM_SCREENS; i++)
    gfx->fillCircle(CX - (NUM_SCREENS - 1) * 8 + i * 16, 444, 4, i == page ? C_ACC : C_DIM);
  if (logger::recording() && (millis() / 500) % 2) gfx->fillCircle(CX, 28, 6, C_BAD);
  if (millis() < toastUntil) {
    gfx->fillRoundRect(CX - 150, CY - 26, 300, 52, 14, RGB565(30, 30, 40));
    textC(toast, CY + 8, u8g2_font_helvB18_tr, C_TXT);
    return;
  }
  bool needsEcu = screenId() <= S_RPM;
  const char* msg = needsEcu ? source::status() : nullptr;
  if (msg) textC(msg, 60, u8g2_font_helvB14_tr, C_WARN);
}

// ======================= touch =======================
volatile bool touchIrq = false;
void IRAM_ATTR onTouch() { touchIrq = true; }
bool touchDown = false, longFired = false;
uint32_t touchStart = 0, lastTouch = 0;

void holdAction(uint32_t heldMs) {
  switch (screenId()) {
    case S_G:
      if (imuOk) { zeroImu(); showToast("G zeroed"); }
      break;
    case S_PERF:
      if (heldMs >= 3000) { perf::clearBests(); showToast("Best times cleared"); }
      break;
    case S_LAP: {
      const gps::Fix& f = gps::fix();
      if (perf::setLine(f)) showToast("Start/finish set");
      else if (f.speedKmh < 10 && perf::hasLine()) { perf::clearLine(); showToast("Line cleared"); }
      else showToast(f.valid ? "Drive over the line" : "No GPS fix");
      break;
    }
    default:
      peakBoost = NAN;
      peakGLat = peakGAcc = peakGBrake = 0;
      showToast("Peaks reset");
  }
  longFired = true;
}

void pollTouch() {
  if (!touchOk) return;
  int16_t x[1], y[1];
  bool pressed = false;
  if (touchIrq || touchDown) {
    touchIrq = false;
    pressed = touch.getPoint(x, y, 1) > 0;
  }
  uint32_t now = millis();
  if (pressed && !touchDown) {
    touchDown = true;
    touchStart = now;
    longFired = false;
  } else if (pressed && touchDown && !longFired) {
    uint32_t held = now - touchStart;
    if (screenId() == S_PERF ? held > 3000 : held > 1000) holdAction(held);
  } else if (!pressed && touchDown) {
    touchDown = false;
    bool wasOff = now - lastTouch > SCREEN_OFF_AFTER_S * 1000UL && !engineRunning();
    if (!longFired && now - touchStart < 600 && !wasOff) page = (page + 1) % NUM_SCREENS;
    lastTouch = now;
  }
}

// ======================= setup / loop =======================
void onPerfResult(const char* name, float t, float trap) {
  logger::perfResult(name, t, trap);
  char s[48];
  snprintf(s, sizeof s, "%s  %.2f s", name, t);
  showToast(s);
}

void setup() {
  Serial.begin(115200);
  Wire.setBufferSize(1100);      // LC76G hands over NMEA in blocks of up to 1 KB
  Wire.begin(IIC_SDA, IIC_SCL, I2C_HZ);

  if (!gfx->begin()) Serial.println("display init failed");
  gfx->fillScreen(C_BG);
  textC("DASH GAUGE", CY, u8g2_font_helvB18_tr, C_ACC);
  gfx->flush();
  panel->setBrightness(BRIGHTNESS);

  touch.setPins(TP_RESET, TP_INT);
  touchOk = touch.begin(Wire, CST92XX_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (touchOk) {
    pinMode(TP_INT, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(TP_INT), onTouch, FALLING);
  } else {
    Serial.println("touch init failed");
  }
  imuOk = imu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (imuOk) {
    imu.configAccelerometer(SensorQMI8658::ACC_RANGE_4G, SensorQMI8658::ACC_ODR_250Hz, SensorQMI8658::LPF_MODE_0);
    imu.enableAccelerometer();
  } else {
    Serial.println("IMU init failed");
  }

  logger::begin();
  perf::begin();
  perf::resultHook = onPerfResult;
  gps::begin();
  source::begin();
  lastTouch = millis();
}

void loop() {
  source::loop();
  gps::loop();
  readImu();
  pollTouch();

  static uint32_t lastSeq = 0;
  const gps::Fix& f = gps::fix();
  if (f.seq != lastSeq) {
    lastSeq = f.seq;
    perf::onFix(f);
  }

  float b = boostKpa();
  if (!isnan(b) && (isnan(peakBoost) || b > peakBoost)) peakBoost = b;

  bool moving = f.valid && f.speedKmh > 5;
  logger::loop(engineRunning() || moving, gLat, gLong);

  uint32_t now = millis();
  static uint32_t rateAt = 0, rateBase = 0;
  if (now - rateAt >= 1000) {
    pktRate = source::packets() - rateBase;
    rateBase = source::packets();
    rateAt = now;
  }

  static uint32_t lastFrame = 0, lastAlive = 0;
  if (now - lastFrame < 33) return;   // ~30 fps
  lastFrame = now;

  if (engineRunning() || moving || now - lastTouch < 5000) lastAlive = now;
  static bool screenOn = true;
  bool wantOn = now - max(lastAlive, lastTouch) < SCREEN_OFF_AFTER_S * 1000UL;
  if (wantOn != screenOn) {
    screenOn = wantOn;
    panel->setBrightness(screenOn ? BRIGHTNESS : 0);
  }
  if (!screenOn) return;

  gfx->fillScreen(C_BG);
  switch (screenId()) {
    case S_BOOST: screenBoost(); break;
    case S_TEMPS: screenTemps(); break;
    case S_TIMING: screenTiming(); break;
    case S_LAMBDA: screenLambda(); break;
    case S_RPM: screenRpm(); break;
    case S_G: screenG(); break;
    case S_PERF: screenPerf(); break;
    case S_LAP: screenLap(); break;
    case S_STATUS: screenStatus(); break;
  }
  overlay();
  gfx->flush();
}
