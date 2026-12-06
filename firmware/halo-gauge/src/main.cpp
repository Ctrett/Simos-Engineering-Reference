// Halo gauge firmware for the Waveshare ESP32-S3-Touch-AMOLED-1.75(-G).
//
// Screens come from JSON layout files (/cfg/screens, editable from the phone app). Data comes from the
// Halo hub over ESP-NOW. With GPS + microSD this gauge can be the car's leader: it logs, times runs and
// laps, and shares GPS/timing with the other gauges. The phone connects over BLE.
//
// Touch: tap = next screen (linked gauges follow), double tap = bookmark in the log,
// hold = screen action (reset peaks, zero G, set lap line, pair; performance: hold 3 s to clear bests).
#include <Arduino.h>
#include <Wire.h>
#include "SensorQMI8658.hpp"
#include "TouchDrvCSTXXX.hpp"
#include "apps.h"
#include "ble.h"
#include "channels_gen.h"
#include "config.h"
#include "draw.h"
#include "gps.h"
#include "layout.h"
#include "logger.h"
#include "net.h"
#include "perf.h"
#include "proto.h"
#include "settings.h"
#include "values.h"

using namespace halo;

// ---------------- Board (Waveshare HARDWARE_REFERENCE.md) ----------------
#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 38
#define LCD_CS 12
#define LCD_RESET 39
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

int page = 0;
bool reloadScreen = true;

// ---------------- toast / alerts ----------------
char toast[40] = "";
uint32_t toastUntil = 0;
void showToast(const char* s) {
  if (!s) return;
  strlcpy(toast, s, sizeof toast);
  toastUntil = millis() + 2500;
}

struct ActiveAlert { uint16_t ch; uint8_t level; bool acked; uint32_t at; };
ActiveAlert alerts[8];
int alertN = 0;
uint32_t hubShiftAt = 0;
uint8_t hubShift = 0;

void setAlert(uint16_t ch, uint8_t level) {
  for (int i = 0; i < alertN; i++)
    if (alerts[i].ch == ch) {
      if (!level) {
        alerts[i] = alerts[--alertN];
        return;
      }
      if (level > alerts[i].level) alerts[i].acked = false;
      alerts[i].level = level;
      alerts[i].at = millis();
      return;
    }
  if (level && alertN < 8) alerts[alertN++] = {ch, level, false, millis()};
}
void ackAlerts(uint16_t ch) {
  for (int i = 0; i < alertN; i++)
    if (!ch || alerts[i].ch == ch) alerts[i].acked = true;
}

// local alert evaluation (works without a hub-side alert config too)
void evalAlerts() {
  const settings::Settings& s = settings::get();
  for (int i = 0; i < s.alertCount; i++) {
    const settings::Alert& a = s.alerts[i];
    float v = values::get(a.ch);
    uint8_t l = 0;
    if (!isnan(v)) {
      auto past = [&](float lim) { return !isnan(lim) && (a.below ? v <= lim : v >= lim); };
      l = past(a.crit) ? 2 : past(a.warn) ? 1 : 0;
      if (a.ch == CH_BATT && !values::engineRunning()) l = 0;   // low voltage only matters with the engine on
    }
    setAlert(a.ch, l);
  }
}

void computeShift() {
  if (hubShiftAt && millis() - hubShiftAt < 1000) {
    layout::shiftLevel = hubShift;
    return;
  }
  float r = values::get(CH_RPM);
  uint8_t l = 0;
  for (int i = 0; i < 4; i++)
    if (!isnan(r) && r >= settings::get().shiftRpm[i]) l = i + 1;
  layout::shiftLevel = l;
}

// ---------------- screens ----------------
void goToPage(int p, bool broadcast) {
  int n = settings::get().screenCount;
  if (n <= 0) return;
  page = ((p % n) + n) % n;
  reloadScreen = true;
  uint8_t g = settings::get().linkGroup;
  if (broadcast && g) {
    uint8_t arg[2] = {g, (uint8_t)page};
    net::sendEvent(proto::EV_PAGE, arg, 2);
  }
}

void loadCurrentScreen() {
  reloadScreen = false;
  layout::load(settings::get().screens[page]);
  uint16_t ch[48];
  int n = layout::channels(ch, 48);
  net::subscribe(ch, n, 20);
}

void overlay() {
  const settings::Settings& s = settings::get();
  for (int i = 0; i < s.screenCount; i++)
    gfx->fillCircle(CX - (s.screenCount - 1) * 8 + i * 16, 444, 4, i == page ? col::ACCENT : col::DIM);
  if (logger::recording() && (millis() / 500) % 2) gfx->fillCircle(CX, 28, 6, col::CRIT);
  if (ble::isConnected()) gfx->fillCircle(CX + 22, 28, 4, col::ACCENT);

  // alert banner: the worst unacknowledged alert
  int worst = -1;
  for (int i = 0; i < alertN; i++)
    if (!alerts[i].acked && (worst < 0 || alerts[i].level > alerts[worst].level)) worst = i;
  if (worst >= 0) {
    const ChannelInfo* c = channelById(alerts[worst].ch);
    float v = values::toDisplay(c ? c->unit : U_COUNT, values::get(alerts[worst].ch));
    char t[40];
    snprintf(t, sizeof t, "%s %.0f%s", c ? c->name : "?", v, c ? values::unitLabel(c->unit) : "");
    bool crit = alerts[worst].level >= 2;
    if (!crit || (millis() / 300) % 2) {
      gfx->fillRoundRect(CX - 170, 46, 340, 44, 12, crit ? col::CRIT : col::WARN);
      textC(t, 76, u8g2_font_helvB18_tf, col::BG);
    }
  }

  if (net::pairOffered()) {
    gfx->fillRoundRect(CX - 160, CY - 40, 320, 80, 16, RGB565(20, 40, 70));
    textC("Pair with this car?", CY - 6, u8g2_font_helvB18_tr, col::TEXT);
    textC("hold to pair", CY + 24, u8g2_font_helvB14_tr, col::SUB);
  }

  if (millis() < toastUntil) {
    gfx->fillRoundRect(CX - 150, CY - 26, 300, 52, 14, RGB565(30, 30, 40));
    textC(toast, CY + 8, u8g2_font_helvB18_tr, col::TEXT);
    return;
  }
  // data link message on gauge screens
  if (!layout::app() && worst < 0) {
    const char* msg = nullptr;
    if (!net::networkId()) msg = "Not paired - see Status screen";
    else if (!net::hubSeen()) msg = "Waiting for hub...";
    else if (!values::lastEcuAt() || millis() - values::lastEcuAt() > DATA_STALE_MS) msg = "No data from ECU";
    if (msg) textC(msg, 60, u8g2_font_helvB14_tr, col::WARN);
  }
}

// ---------------- touch ----------------
volatile bool touchIrq = false;
void IRAM_ATTR onTouch() { touchIrq = true; }
bool touchDown = false, holdFired = false;
uint32_t touchStart = 0, lastTouch = 0, lastTapAt = 0;
bool pendingTap = false;
bool screenOn = true;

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
    holdFired = false;
  } else if (pressed && touchDown && !holdFired) {
    const char* app = net::pairOffered() ? "status" : layout::app();
    if (now - touchStart > apps::holdTimeMs(app)) {
      holdFired = true;
      showToast(apps::holdAction(app, now - touchStart));
    }
  } else if (!pressed && touchDown) {
    touchDown = false;
    bool wasOff = !screenOn;
    lastTouch = now;
    if (holdFired || wasOff || now - touchStart > 600) return;
    // an unacknowledged alert: first tap acknowledges it on every gauge
    for (int i = 0; i < alertN; i++)
      if (!alerts[i].acked) {
        uint8_t arg[2];
        proto::put16(arg, alerts[i].ch);
        net::sendEvent(proto::EV_ALERT_ACK, arg, 2);
        ackAlerts(0);
        return;
      }
    if (pendingTap && now - lastTapAt < 350) {   // double tap
      pendingTap = false;
      logger::mark();
      net::sendEvent(proto::EV_MARK, nullptr, 0);
      showToast("Marked");
    } else {
      pendingTap = true;
      lastTapAt = now;
    }
  }
  if (pendingTap && !touchDown && now - lastTapAt >= 350) {   // single tap confirmed
    pendingTap = false;
    goToPage(page + 1, true);
  }
}

// ---------------- callbacks ----------------
void onPerfResult(const char* name, float t, float trap) {
  logger::perfResult(name, t, trap);
  char s[40];
  snprintf(s, sizeof s, "%s  %.2f s", name, t);
  showToast(s);
}

void onSettingsChanged(const char* key) {
  if (!strcmp(key, "screens") || !strncmp(key, "/cfg/screens/", 13)) {
    if (page >= settings::get().screenCount) page = 0;
    reloadScreen = true;
  }
  if (!strcmp(key, "brightness")) panel->setBrightness(settings::get().brightness);
  if (!strcmp(key, "units")) reloadScreen = true;
}

void setup() {
  ble::guardBoot();
  Serial.begin(115200);
  Wire.setBufferSize(1100);   // LC76G hands over NMEA in blocks of up to 1 KB
  Wire.begin(IIC_SDA, IIC_SCL, I2C_HZ);

  if (!gfx->begin()) Serial.println("display init failed");
  gfx->fillScreen(col::BG);
  textC("HALO", CY, u8g2_font_helvB18_tr, col::ACCENT);
  gfx->flush();

  settings::begin();
  panel->setBrightness(settings::get().brightness);

  touch.setPins(TP_RESET, TP_INT);
  touchOk = touch.begin(Wire, CST92XX_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (touchOk) {
    pinMode(TP_INT, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(TP_INT), onTouch, FALLING);
  }
  imuOk = imu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (imuOk) {
    imu.configAccelerometer(SensorQMI8658::ACC_RANGE_4G, SensorQMI8658::ACC_ODR_250Hz, SensorQMI8658::LPF_MODE_0);
    imu.enableAccelerometer();
  }
  apps::begin(imuOk);

  logger::begin();
  perf::begin();
  perf::resultHook = onPerfResult;
  gps::begin();

  uint8_t caps = (imuOk ? proto::CAP_IMU : 0) | (logger::cardOk() ? proto::CAP_SD : 0);
  // the GPS is detected a moment after begin(); give it a second before deciding the caps
  uint32_t t = millis();
  while (millis() - t < 1200) gps::loop();
  if (gps::present()) caps |= proto::CAP_GPS;
  net::begin(caps);
  net::onPage = [](uint8_t g, uint8_t p) {
    if (g && g == settings::get().linkGroup) goToPage(p, false);
  };
  net::onAlert = [](uint16_t ch, uint8_t l) { setAlert(ch, l); };
  net::onAlertAck = [](uint16_t ch) { ackAlerts(ch); };
  net::onShift = [](uint8_t l) {
    hubShift = l;
    hubShiftAt = millis();
  };
  net::onMark = []() { logger::mark(); };
  net::onFileReceived = [](const char* path) { onSettingsChanged(path); };

  ble::onSettingsChanged = onSettingsChanged;
  ble::onEvent = [](const uint8_t* p, int n) {
    if (n >= 1 && p[0] == proto::EV_MARK) logger::mark();
  };
  ble::begin();
  lastTouch = millis();
}

void loop() {
  net::loop();
  ble::loop();
  gps::loop();
  apps::loop();
  pollTouch();

  static uint32_t lastSeq = 0;
  const gps::Fix& f = gps::fix();
  if (f.seq != lastSeq) {
    lastSeq = f.seq;
    perf::onFix(f);
    if (f.valid) {
      values::set(CH_GPS_SPEED, f.speedKmh);
      values::set(CH_GPS_LAT, f.lat);
      values::set(CH_GPS_LON, f.lon);
      values::set(CH_GPS_COURSE, f.course);
      values::set(CH_GPS_SATS, f.sats);
    }
  }

  bool moving = f.valid && f.speedKmh > 5;
  if (net::isLeader() || !net::networkId()) logger::loop(values::engineRunning() || moving);

  uint32_t now = millis();
  static uint32_t lastFrame = 0, lastAlive = 0, lastAlertEval = 0;
  if (now - lastAlertEval >= 250) {
    lastAlertEval = now;
    evalAlerts();
  }
  if (now - lastFrame < 33) return;   // ~30 fps
  lastFrame = now;

  if (values::engineRunning() || moving || ble::isConnected()) lastAlive = now;
  bool wantOn = now - max(lastAlive, lastTouch) < settings::get().screenOffS * 1000UL;
  if (wantOn != screenOn) {
    screenOn = wantOn;
    panel->setBrightness(screenOn ? settings::get().brightness : 0);
  }
  if (!screenOn) return;

  if (reloadScreen) loadCurrentScreen();
  computeShift();
  gfx->fillScreen(col::BG);
  layout::draw();
  overlay();
  gfx->flush();
}
