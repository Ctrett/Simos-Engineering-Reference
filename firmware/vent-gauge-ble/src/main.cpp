// Vent gauge: Waveshare ESP32-S3-Touch-AMOLED-1.75 + Macchina A0 (BLE ISO-TP bridge)
// polling a Simos 18 ECU over UDS 0x22, no wiring to the car except power.
//
// Touch: tap = next screen, hold 1 s = reset peaks (on the G screen: re-zero).
#include <Arduino.h>
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include <U8g2lib.h>
#include "SensorQMI8658.hpp"
#include "TouchDrvCSTXXX.hpp"

#include "a0_bridge.h"
#include "config.h"
#include "pids.h"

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
constexpr int NUM_SCREENS = 6;
int screen = START_SCREEN;

// colours
const uint16_t C_BG = RGB565_BLACK;
const uint16_t C_DIM = RGB565(40, 40, 48);
const uint16_t C_TXT = RGB565_WHITE;
const uint16_t C_SUB = RGB565(150, 150, 160);
const uint16_t C_ACC = RGB565(0, 170, 255);
const uint16_t C_OK = RGB565(0, 200, 120);
const uint16_t C_WARN = RGB565(255, 170, 0);
const uint16_t C_BAD = RGB565(255, 40, 40);

// ---------------- Polling state ----------------
struct Request {
  PidId ids[8];
  uint8_t n;
};
Request current;
bool awaiting = false;
uint32_t sentAt = 0, lastReplyAt = 0, lastEngineRunAt = 0;
uint32_t requestCount = 0;
uint8_t timeouts = 0;
// identifiers queued for one-by-one probing after the ECU rejected a group
PidId probeQueue[P_COUNT];
uint8_t probeN = 0;

// ---------------- Derived values / peaks ----------------
float peakBoost = NAN, peakGLat = 0, peakGAcc = 0, peakGBrake = 0;
float gLat = 0, gLong = 0, gZeroX = 0, gZeroZ = 0;

static inline float val(PidId p) { return PIDS[p].value; }
static inline bool has(PidId p) { return !isnan(PIDS[p].value); }

float boostKpa() {
  if (!has(P_MAP)) return NAN;
  float amb = has(P_AMB_PRESS) ? val(P_AMB_PRESS) : 101.3f;
  return val(P_MAP) - amb;
}
float boostDisplay(float kpa) { return UNITS_PSI ? kpa * 0.1450377f : kpa / 100.0f; }
float tempDisplay(float c) { return UNITS_FAHRENHEIT ? c * 1.8f + 32.0f : c; }

// ======================= ECU polling =======================
void buildRequest() {
  current.n = 0;
  if (probeN) {                       // finding which identifier the ECU rejects
    current.ids[current.n++] = probeQueue[--probeN];
    return;
  }
  const PidId* group;
  uint8_t n;
  uint32_t k = requestCount++;
  if (k % 2 == 0) { group = FAST_GROUP; n = FAST_GROUP_N; }
  else if (k % 4 == 1) { group = SLOW_GROUP; n = SLOW_GROUP_N; }
  else { group = EXTRA_GROUP; n = EXTRA_GROUP_N; }
  for (uint8_t i = 0; i < n && current.n < 8; i++)
    if (PIDS[group[i]].enabled) current.ids[current.n++] = group[i];
}

void sendNextRequest() {
  for (int tries = 0; tries < 3; tries++) {
    buildRequest();
    if (current.n) break;
  }
  if (!current.n) return;
  uint8_t buf[1 + 2 * 8];
  size_t len = 0;
  buf[len++] = 0x22;
  for (uint8_t i = 0; i < current.n; i++) {
    buf[len++] = PIDS[current.ids[i]].did >> 8;
    buf[len++] = PIDS[current.ids[i]].did & 0xFF;
  }
  if (a0::send(buf, len)) {
    awaiting = true;
    sentAt = millis();
  }
}

void handleReply(const uint8_t* d, size_t n) {
  if (n >= 3 && d[0] == 0x7F) {
    if (d[2] == 0x78) return;          // "response pending", keep waiting
    awaiting = false;
    if (current.n > 1) {               // a group failed: probe each identifier alone
      for (uint8_t i = 0; i < current.n && probeN < P_COUNT; i++) probeQueue[probeN++] = current.ids[i];
    } else if (current.n == 1) {
      PIDS[current.ids[0]].enabled = false;
      Serial.printf("ECU rejected %s (0x%04X), NRC 0x%02X - disabled\n", PIDS[current.ids[0]].name,
                    PIDS[current.ids[0]].did, d[2]);
    }
    return;
  }
  if (n < 1 || d[0] != 0x62) return;
  size_t i = 1;
  while (i + 2 <= n) {
    uint16_t did = (d[i] << 8) | d[i + 1];
    i += 2;
    int idx = findPidByDid(did);
    if (idx < 0) break;                // unknown identifier: can't know its length
    Pid& p = PIDS[idx];
    if (i + p.len > n) break;
    float raw;
    if (p.len == 1) raw = p.isSigned ? (float)(int8_t)d[i] : (float)d[i];
    else {
      uint16_t u = (d[i] << 8) | d[i + 1];
      raw = p.isSigned ? (float)(int16_t)u : (float)u;
    }
    i += p.len;
    p.value = p.convert(raw);
  }
  awaiting = false;
  timeouts = 0;
  lastReplyAt = millis();
  if (has(P_RPM) && val(P_RPM) > 300) lastEngineRunAt = lastReplyAt;
  float b = boostKpa();
  if (!isnan(b) && (isnan(peakBoost) || b > peakBoost)) peakBoost = b;
}

void pollEcu() {
  a0::Response r;
  while (a0::receive(r)) handleReply(r.data, r.len);
  if (a0::state() != a0::State::Connected) {
    awaiting = false;
    return;
  }
  uint32_t now = millis();
  if (awaiting && now - sentAt > REQUEST_TIMEOUT_MS) {
    awaiting = false;
    if (timeouts < 255) timeouts++;
  }
  if (!awaiting && now - sentAt >= MIN_REQUEST_GAP_MS) sendNextRequest();
}

// ======================= IMU =======================
void readImu() {
  if (!imuOk || !imu.getDataReady()) return;
  float x, y, z;
  if (!imu.getAccelerometer(x, y, z)) return;
  // Screen mounted roughly upright facing the driver: X = lateral, Z = fore/aft.
  // Hold on the G screen to re-zero for your mounting angle.
  const float a = 0.15f;   // smoothing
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

// ======================= Drawing helpers =======================
void textCentered(const char* s, int y, const uint8_t* font, uint16_t color) {
  gfx->setFont(font);
  gfx->setTextColor(color);
  int16_t x1, y1;
  uint16_t w, h;
  gfx->getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  gfx->setCursor(CX - (int)w / 2 - x1, y);
  gfx->print(s);
}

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

// 270° gauge sweep from 135° (7:30) to 405° (4:30)
void gaugeArc(float v, float lo, float hi, float warn, uint16_t color) {
  arc(196, 222, 135, 405, C_DIM);
  if (isnan(v)) return;
  float t = constrain((v - lo) / (hi - lo), 0.0f, 1.0f);
  arc(196, 222, 135, 135 + 270 * t, v >= warn ? C_BAD : color);
}

void tick(float v, float lo, float hi, uint16_t c) {
  if (isnan(v)) return;
  float t = constrain((v - lo) / (hi - lo), 0.0f, 1.0f);
  float a = 135 + 270 * t;
  arc(190, 228, a - 1.2f, a + 1.2f, c);
}

void fmt(char* b, size_t n, float v, int decimals) {
  if (isnan(v)) snprintf(b, n, "--");
  else snprintf(b, n, "%.*f", decimals, v);
}

void hbar(int x, int y, int w, int h, float t, uint16_t c) {
  gfx->fillRoundRect(x, y, w, h, h / 2, C_DIM);
  if (!isnan(t)) gfx->fillRoundRect(x, y, max(h, (int)(w * constrain(t, 0.0f, 1.0f))), h, h / 2, c);
}

// ======================= Screens =======================
void screenBoost() {
  float lo = UNITS_PSI ? BOOST_MIN_PSI : BOOST_MIN_PSI / 14.5038f;
  float hi = UNITS_PSI ? BOOST_MAX_PSI : BOOST_MAX_PSI / 14.5038f;
  float warn = UNITS_PSI ? BOOST_WARN_PSI : BOOST_WARN_PSI / 14.5038f;
  float b = boostKpa();
  float bd = isnan(b) ? NAN : boostDisplay(b);
  gaugeArc(bd, lo, hi, warn, C_ACC);
  float sp = has(P_MAP_SP) ? boostDisplay(val(P_MAP_SP) - (has(P_AMB_PRESS) ? val(P_AMB_PRESS) : 101.3f)) : NAN;
  tick(sp, lo, hi, C_TXT);
  if (!isnan(peakBoost)) tick(boostDisplay(peakBoost), lo, hi, C_WARN);
  char s[16];
  fmt(s, sizeof s, bd, 1);
  textCentered("BOOST", 150, u8g2_font_helvB18_tr, C_ACC);
  textCentered(s, 280, u8g2_font_logisoso92_tn, bd >= warn ? C_BAD : C_TXT);
  textCentered(UNITS_PSI ? "psi" : "bar", 320, u8g2_font_helvB18_tr, C_SUB);
  char a[24], p[24];
  fmt(s, sizeof s, sp, 1);
  snprintf(a, sizeof a, "SP %s", s);
  fmt(s, sizeof s, isnan(peakBoost) ? NAN : boostDisplay(peakBoost), 1);
  snprintf(p, sizeof p, "PK %s", s);
  textAt(a, CX - 70, 375, u8g2_font_helvB14_tr, C_SUB);
  textAt(p, CX + 70, 375, u8g2_font_helvB14_tr, C_WARN);
}

void tempRow(const char* label, PidId pid, float warnC, float maxC, int y) {
  float c = val(pid);
  float d = isnan(c) ? NAN : tempDisplay(c);
  uint16_t col = isnan(c) ? C_SUB : (c >= warnC ? C_BAD : (c < 60 && pid != P_IAT ? C_ACC : C_OK));
  char s[16];
  fmt(s, sizeof s, d, 0);
  textAt(label, 95, y, u8g2_font_helvB18_tr, C_SUB, -1);
  textAt(s, 371, y + 4, u8g2_font_logisoso42_tn, col, 1);
  hbar(95, y + 16, 276, 10, isnan(c) ? NAN : c / maxC, col);
}

void screenTemps() {
  textCentered(UNITS_FAHRENHEIT ? "TEMPS  \xb0" "F" : "TEMPS  \xb0" "C", 92, u8g2_font_helvB18_tf, C_ACC);
  tempRow("OIL", P_OIL, OIL_WARN_C, 150, 165);
  tempRow("COOLANT", P_COOLANT, COOLANT_WARN_C, 130, 260);
  tempRow("IAT", P_IAT, IAT_WARN_C, 80, 355);
}

void screenTiming() {
  char s[16];
  textCentered("TIMING", 100, u8g2_font_helvB18_tr, C_ACC);
  fmt(s, sizeof s, val(P_IGN), 1);
  textCentered(s, 200, u8g2_font_logisoso62_tn, C_TXT);
  textCentered("deg avg", 232, u8g2_font_helvB14_tr, C_SUB);
  textCentered("KNOCK PULL / CYL", 275, u8g2_font_helvB14_tr, C_SUB);
  const PidId k[4] = {P_KNOCK1, P_KNOCK2, P_KNOCK3, P_KNOCK4};
  for (int i = 0; i < 4; i++) {
    int x = 118 + i * 62;
    float v = val(k[i]);
    float pull = isnan(v) ? NAN : fabsf(v);
    uint16_t col = isnan(v) ? C_SUB : (pull >= KNOCK_WARN_DEG ? C_BAD : (pull > 0.5f ? C_WARN : C_OK));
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
  float lam = has(P_AFR) ? val(P_AFR) / 14.7f : NAN;
  float tgt = has(P_AFR_SP) ? val(P_AFR_SP) / 14.7f : NAN;
  gaugeArc(lam, 0.7f, 1.3f, 99, C_ACC);
  tick(tgt, 0.7f, 1.3f, C_TXT);
  char s[16], t[24];
  textCentered("LAMBDA", 150, u8g2_font_helvB18_tr, C_ACC);
  fmt(s, sizeof s, lam, 2);
  uint16_t col = isnan(lam) ? C_SUB : (lam > 1.05f && has(P_MAP) && boostKpa() > 20 ? C_BAD : C_TXT);
  textCentered(s, 280, u8g2_font_logisoso92_tn, col);
  fmt(s, sizeof s, tgt, 2);
  snprintf(t, sizeof t, "TARGET %s", s);
  textCentered(t, 330, u8g2_font_helvB14_tr, C_SUB);
  fmt(s, sizeof s, val(P_AFR), 1);
  snprintf(t, sizeof t, "AFR %s", s);
  textCentered(t, 365, u8g2_font_helvB14_tr, C_SUB);
}

void screenG() {
  const int R = 170;
  gfx->drawCircle(CX, CY, R, C_DIM);
  gfx->drawCircle(CX, CY, R / 2, C_DIM);
  gfx->drawFastHLine(CX - R, CY, 2 * R, C_DIM);
  gfx->drawFastVLine(CX, CY - R, 2 * R, C_DIM);
  if (!imuOk) {
    textCentered("IMU not found", CY, u8g2_font_helvB18_tr, C_BAD);
    return;
  }
  int dx = (int)(R * constrain(gLat / G_MAX, -1.0f, 1.0f));
  int dy = (int)(-R * constrain(gLong / G_MAX, -1.0f, 1.0f));
  gfx->fillCircle(CX + dx, CY + dy, 16, C_ACC);
  char s[32];
  snprintf(s, sizeof s, "%.2f g", sqrtf(gLat * gLat + gLong * gLong));
  textCentered(s, 100, u8g2_font_helvB18_tr, C_TXT);
  snprintf(s, sizeof s, "LAT %.2f  ACC %.2f  BRK %.2f", peakGLat, peakGAcc, peakGBrake);
  textCentered(s, 395, u8g2_font_helvB12_tr, C_WARN);
}

void screenRpm() {
  float r = val(P_RPM);
  bool shift = !isnan(r) && r >= SHIFT_RPM;
  if (shift && (millis() / 80) % 2) gfx->fillScreen(C_BAD);
  gaugeArc(r, 0, RPM_MAX, SHIFT_RPM, C_ACC);
  char s[16], t[24];
  fmt(s, sizeof s, r, 0);
  textCentered("RPM", 150, u8g2_font_helvB18_tr, C_ACC);
  textCentered(s, 260, u8g2_font_logisoso78_tn, C_TXT);
  float g = val(P_GEAR);
  if (isnan(g) || g < 1 || g > 8) snprintf(t, sizeof t, "GEAR -");
  else snprintf(t, sizeof t, "GEAR %d", (int)g);
  textCentered(t, 320, u8g2_font_helvB18_tr, C_SUB);
  float sp = has(P_SPEED) ? (UNITS_MPH ? val(P_SPEED) / 1.609344f : val(P_SPEED)) : NAN;
  fmt(s, sizeof s, sp, 0);
  snprintf(t, sizeof t, "%s %s", s, UNITS_MPH ? "mph" : "km/h");
  textCentered(t, 365, u8g2_font_helvB18_tr, C_SUB);
}

void statusOverlay() {
  // shift light ring on every screen
  if (screen != 5 && has(P_RPM) && val(P_RPM) >= SHIFT_RPM) arc(226, 233, 0, 360, C_BAD);
  // page dots
  for (int i = 0; i < NUM_SCREENS; i++)
    gfx->fillCircle(CX - (NUM_SCREENS - 1) * 9 + i * 18, 440, 4, i == screen ? C_ACC : C_DIM);
  const char* msg = nullptr;
  switch (a0::state()) {
    case a0::State::Idle:
    case a0::State::Scanning: msg = "Searching for A0..."; break;
    case a0::State::Connecting: msg = "Connecting to A0..."; break;
    case a0::State::Connected:
      if (timeouts > 5) msg = "No reply from ECU";
      else if (!lastReplyAt) msg = "Waiting for ECU...";
      break;
  }
  if (msg) textCentered(msg, 60, u8g2_font_helvB14_tr, C_WARN);
}

// ======================= Touch =======================
volatile bool touchIrq = false;
void IRAM_ATTR onTouch() { touchIrq = true; }
bool touchDown = false;
uint32_t touchStart = 0;
bool longFired = false;
uint32_t lastActivity = 0;

void resetPeaks() {
  if (screen == 4 && imuOk) zeroImu();
  peakBoost = NAN;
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
  } else if (pressed && touchDown && !longFired && now - touchStart > 1000) {
    longFired = true;
    resetPeaks();
  } else if (!pressed && touchDown) {
    touchDown = false;
    if (!longFired && now - touchStart < 600) {
      bool wasOff = now - lastActivity > SCREEN_OFF_AFTER_S * 1000UL;
      if (!wasOff) screen = (screen + 1) % NUM_SCREENS;
    }
    lastActivity = now;
  }
}

// ======================= Setup / loop =======================
void setup() {
  Serial.begin(115200);
  Wire.begin(IIC_SDA, IIC_SCL);

  if (!gfx->begin()) Serial.println("display init failed");
  gfx->fillScreen(C_BG);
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

  a0::begin(A0_NAME_FILTER);
  lastActivity = millis();
}

void loop() {
  a0::loop();
  pollEcu();
  readImu();
  pollTouch();

  static uint32_t lastFrame = 0;
  uint32_t now = millis();
  if (now - lastFrame < 33) return;   // ~30 fps
  lastFrame = now;

  // blank the screen when the engine has been off / no data for a while
  uint32_t lastAlive = max(lastEngineRunAt, lastActivity);
  static bool screenOn = true;
  bool wantOn = now - lastAlive < SCREEN_OFF_AFTER_S * 1000UL;
  if (wantOn != screenOn) {
    screenOn = wantOn;
    panel->setBrightness(screenOn ? BRIGHTNESS : 0);
  }
  if (!screenOn) return;

  gfx->fillScreen(C_BG);
  switch (screen) {
    case 0: screenBoost(); break;
    case 1: screenTemps(); break;
    case 2: screenTiming(); break;
    case 3: screenLambda(); break;
    case 4: screenG(); break;
    case 5: screenRpm(); break;
  }
  statusOverlay();
  gfx->flush();
}
