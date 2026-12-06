#include "apps.h"
#include "SensorQMI8658.hpp"
#include "channels_gen.h"
#include "config.h"
#include "draw.h"
#include "gps.h"
#include "layout.h"
#include "logger.h"
#include "net.h"
#include "perf.h"
#include "settings.h"
#include "values.h"

extern SensorQMI8658 imu;

using namespace halo;

namespace apps {
bool bleConnected = false;

namespace {
bool gImu = false;
float gl = 0, gg = 0, zeroX = 0, zeroZ = 0, pkLat = 0, pkAcc = 0, pkBrk = 0;
constexpr int TRAIL_N = 40;
int8_t trailX[TRAIL_N], trailY[TRAIL_N];
int trailHead = 0;

void zero() {
  float x, y, z, sx = 0, sz = 0;
  int n = 0;
  for (int i = 0; i < 50; i++) {
    if (imu.getAccelerometer(x, y, z)) {
      sx += x;
      sz += z;
      n++;
    }
    delay(4);
  }
  if (n) {
    zeroX = sx / n;
    zeroZ = sz / n;
  }
  gl = gg = pkLat = pkAcc = pkBrk = 0;
}

float speedKmh() {
  const gps::Fix& f = gps::fix();
  if (f.valid) return f.speedKmh;
  float s = values::get(CH_GPS_SPEED);
  return isnan(s) ? values::get(CH_SPEED) : s;
}

void gmeter() {
  const int R = 170;
  gfx->drawCircle(CX, CY, R, col::DIM);
  gfx->drawCircle(CX, CY, R / 2, col::DIM);
  gfx->drawFastHLine(CX - R, CY, 2 * R, col::DIM);
  gfx->drawFastVLine(CX, CY - R, 2 * R, col::DIM);
  if (!gImu) {
    textC("IMU not found", CY, u8g2_font_helvB18_tr, col::CRIT);
    return;
  }
  int dx = (int)(R * constrain(gl / G_MAX, -1.0f, 1.0f));
  int dy = (int)(-R * constrain(gg / G_MAX, -1.0f, 1.0f));
  for (int i = 0; i < TRAIL_N; i++) {
    int j = (trailHead + i) % TRAIL_N;
    uint8_t c = 20 + i * 2;
    gfx->fillCircle(CX + trailX[j] * R / 100, CY + trailY[j] * R / 100, 4, RGB565(0, c, c * 2));
  }
  trailX[trailHead] = dx * 100 / R;
  trailY[trailHead] = dy * 100 / R;
  trailHead = (trailHead + 1) % TRAIL_N;
  gfx->fillCircle(CX + dx, CY + dy, 16, col::ACCENT);
  char s[48];
  snprintf(s, sizeof s, "%.2f g", sqrtf(gl * gl + gg * gg));
  textC(s, 100, u8g2_font_helvB18_tr, col::TEXT);
  snprintf(s, sizeof s, "LAT %.2f  ACC %.2f  BRK %.2f", pkLat, pkAcc, pkBrk);
  textC(s, 395, u8g2_font_helvB12_tr, col::WARN);
}

void perfRow(int y, perf::Run r, const char* label) {
  perf::Result l = perf::last(r), b = perf::best(r);
  char s[24], t[16];
  textAt(label, 88, y, u8g2_font_helvB14_tr, col::SUB, -1);
  if (l.have) {
    if (l.trapKmh > 0) snprintf(s, sizeof s, "%.2f @%.0f", l.t, values::toDisplay(U_KMH, l.trapKmh));
    else snprintf(s, sizeof s, "%.2f", l.t);
  } else {
    snprintf(s, sizeof s, "--");
  }
  textAt(s, 318, y, u8g2_font_helvB14_tr, l.have ? col::TEXT : col::DIM, 1);
  if (b.have) snprintf(t, sizeof t, "%.2f", b.t);
  else snprintf(t, sizeof t, "-");
  textAt(t, 380, y, u8g2_font_helvB14_tr, col::WARN, 1);
}

void perfApp() {
  bool mph = values::units().speed == 0;
  const char* unit = values::unitLabel(U_KMH);
  if (!gps::fix().valid) {
    // follower without GPS: show the leader's live timer
    float e = values::get(CH_PERF_ELAPSED);
    textC(gps::present() ? "WAITING FOR GPS FIX" : "NO GPS ON THIS GAUGE", 92, u8g2_font_helvB14_tr, col::WARN);
    char s[24];
    fmt(s, sizeof s, e, 1);
    textC(s, 230, u8g2_font_logisoso62_tn, isnan(e) ? col::DIM : col::ACCENT);
    textC(isnan(e) ? "results show on the GPS gauge" : "leader timer", 270, u8g2_font_helvB14_tr, col::SUB);
    return;
  }
  const char* st = "";
  uint16_t stc = col::SUB;
  switch (perf::state()) {
    case perf::State::NoFix: st = "WAITING FOR GPS FIX"; stc = col::WARN; break;
    case perf::State::NeedStop: st = "STOP TO ARM"; break;
    case perf::State::Armed: st = "READY - LAUNCH!"; stc = col::OK; break;
    case perf::State::Running: st = "RUNNING"; stc = col::ACCENT; break;
    case perf::State::Done: st = "DONE - STOP TO ARM"; break;
  }
  textC(st, 92, u8g2_font_helvB14_tr, stc);
  char s[24];
  bool run = perf::state() == perf::State::Running;
  if (run) snprintf(s, sizeof s, "%.1f", perf::elapsed());
  else fmt(s, sizeof s, values::toDisplay(U_KMH, speedKmh()), 0);
  textC(s, 180, u8g2_font_logisoso62_tn, run ? col::ACCENT : col::TEXT);
  textC(run ? "s" : unit, 212, u8g2_font_helvB14_tr, col::SUB);
  textAt("LAST", 318, 240, u8g2_font_helvB10_tr, col::SUB, 1);
  textAt("BEST", 380, 240, u8g2_font_helvB10_tr, col::WARN, 1);
  if (mph) {
    perfRow(268, perf::R_0_30MPH, "0-30");
    perfRow(298, perf::R_0_60MPH, "0-60");
  } else {
    perfRow(268, perf::R_0_100KMH, "0-100");
    perfRow(298, perf::R_0_60MPH, "0-60 mph");
  }
  perfRow(328, perf::R_60_130MPH, mph ? "60-130" : "97-209");
  perfRow(358, perf::R_EIGHTH, "1/8 mi");
  perfRow(388, perf::R_QUARTER, "1/4 mi");
}

void lapApp() {
  char s[24], t[32];
  if (!gps::fix().valid && !isnan(values::get(CH_LAP_TIME))) {   // follower: leader's lap
    textC("LAP", 105, u8g2_font_helvB18_tr, col::ACCENT);
    fmtLap(s, sizeof s, values::get(CH_LAP_TIME), 1);
    textC(s, 205, u8g2_font_logisoso62_tn, col::TEXT);
    float d = values::get(CH_LAP_DELTA);
    if (!isnan(d)) {
      snprintf(s, sizeof s, "%+.2f", d);
      textC(s, 275, u8g2_font_logisoso42_tn, d <= 0 ? col::OK : col::CRIT);
    }
    return;
  }
  if (!perf::hasLine()) {
    textC("LAP TIMER", 130, u8g2_font_helvB18_tr, col::ACCENT);
    textC("Hold the screen while", 210, u8g2_font_helvB14_tr, col::TEXT);
    textC("driving over your", 240, u8g2_font_helvB14_tr, col::TEXT);
    textC("start/finish line", 270, u8g2_font_helvB14_tr, col::TEXT);
    bool ok = gps::fix().valid;
    textC(ok ? "GPS OK" : "Waiting for GPS fix", 330, u8g2_font_helvB14_tr, ok ? col::OK : col::WARN);
    return;
  }
  snprintf(t, sizeof t, perf::lapRunning() ? "LAP %d" : "CROSS THE LINE", perf::lapCount() + 1);
  textC(t, 105, u8g2_font_helvB18_tr, col::ACCENT);
  fmtLap(s, sizeof s, perf::lapRunning() ? perf::lapCurrent() : NAN, 1);
  textC(s, 205, u8g2_font_logisoso62_tn, col::TEXT);
  float d = perf::lapDelta();
  if (!isnan(d)) {
    snprintf(s, sizeof s, "%+.2f", d);
    textC(s, 275, u8g2_font_logisoso42_tn, d <= 0 ? col::OK : col::CRIT);
  }
  fmtLap(s, sizeof s, perf::lapLast(), 2);
  snprintf(t, sizeof t, "LAST  %s", s);
  textC(t, 330, u8g2_font_helvB18_tr, col::TEXT);
  fmtLap(s, sizeof s, perf::lapBestTime(), 2);
  snprintf(t, sizeof t, "BEST  %s", s);
  textC(t, 365, u8g2_font_helvB18_tr, col::WARN);
}

void statusApp() {
  char s[64];
  textC("STATUS", 80, u8g2_font_helvB18_tr, col::ACCENT);
  snprintf(s, sizeof s, "%s  %06lX  v" FW_VERSION_STR, settings::get().name, (unsigned long)net::myId());
  textC(s, 115, u8g2_font_helvB12_tr, col::SUB);
  if (!net::networkId()) {
    snprintf(s, sizeof s, "Not paired with a car");
    textC(s, 150, u8g2_font_helvB14_tr, col::WARN);
  } else {
    snprintf(s, sizeof s, "Car %08lX  %s", (unsigned long)net::networkId(), net::isLeader() ? "LEADER" : "follower");
    textC(s, 150, u8g2_font_helvB14_tr, col::TEXT);
  }
  bool ecu = values::lastEcuAt() && millis() - values::lastEcuAt() < DATA_STALE_MS;
  snprintf(s, sizeof s, "Hub %s   ECU %s", net::hubSeen() ? "OK" : "--", ecu ? "OK" : "no data");
  textC(s, 178, u8g2_font_helvB14_tr, ecu ? col::OK : col::WARN);
  const net::Peer* p;
  int n = net::peers(&p), gauges = 0;
  for (int i = 0; i < n; i++)
    if (p[i].kind == 2 && millis() - p[i].seenAt < 6000) gauges++;
  snprintf(s, sizeof s, "Other gauges: %d   Phone: %s", gauges, bleConnected ? "connected" : "--");
  textC(s, 206, u8g2_font_helvB14_tr, col::SUB);
  const gps::Fix& f = gps::fix();
  if (gps::present()) snprintf(s, sizeof s, "GPS %s %s %u sats %.1f Hz", gps::via(), f.valid ? "FIX" : "no fix", f.sats, gps::rateHz());
  else snprintf(s, sizeof s, "No GPS on this gauge");
  textC(s, 240, u8g2_font_helvB14_tr, f.valid ? col::OK : col::SUB);
  if (!logger::cardOk()) snprintf(s, sizeof s, "microSD: none");
  else if (logger::recording()) snprintf(s, sizeof s, "REC %s  %lu rows", logger::file(), (unsigned long)logger::rows());
  else snprintf(s, sizeof s, "microSD ready");
  textC(s, 268, u8g2_font_helvB14_tr, logger::recording() ? col::CRIT : col::SUB);
  char b[12];
  fmt(b, sizeof b, values::get(CH_BATT), 1);
  snprintf(s, sizeof s, "Battery %s V   IMU %s", b, gImu ? "OK" : "--");
  textC(s, 296, u8g2_font_helvB14_tr, col::SUB);
  if (!net::networkId() || net::pairOffered()) textC("Hold to pair with a car", 345, u8g2_font_helvB14_tr, col::ACCENT);
}
}  // namespace

void begin(bool imuOk) { gImu = imuOk; }

void loop() {
  if (!gImu || !imu.getDataReady()) return;
  float x, y, z;
  if (!imu.getAccelerometer(x, y, z)) return;
  const float a = 0.15f;   // screen faces the driver: X lateral, Z fore/aft
  gl = gl * (1 - a) + (x - zeroX) * a;
  gg = gg * (1 - a) + (z - zeroZ) * a;
  pkLat = max(pkLat, fabsf(gl));
  pkAcc = max(pkAcc, gg);
  pkBrk = max(pkBrk, -gg);
  values::set(CH_G_LAT, gl);
  values::set(CH_G_LONG, gg);
}

float gLat() { return gl; }
float gLong() { return gg; }

uint32_t holdTimeMs(const char* app) { return app && !strcmp(app, "perf") ? 3000 : 1000; }

const char* holdAction(const char* app, uint32_t heldMs) {
  static char msg[32];
  if (!app) {
    layout::resetPeaks();
    pkLat = pkAcc = pkBrk = 0;
    return "Peaks reset";
  }
  if (!strcmp(app, "gmeter")) {
    if (!gImu) return nullptr;
    zero();
    return "G zeroed";
  }
  if (!strcmp(app, "perf")) {
    perf::clearBests();
    return "Best times cleared";
  }
  if (!strcmp(app, "lap")) {
    const gps::Fix& f = gps::fix();
    if (perf::setLine(f)) return "Start/finish set";
    if (f.speedKmh < 10 && perf::hasLine()) {
      perf::clearLine();
      return "Line cleared";
    }
    return f.valid ? "Drive over the line" : "No GPS fix";
  }
  if (!strcmp(app, "status")) {
    if (net::pairOffered()) {
      net::acceptPair();
      snprintf(msg, sizeof msg, "Paired %08lX", (unsigned long)net::networkId());
      return msg;
    }
    return net::networkId() ? "Already paired" : "No car offering pairing";
  }
  (void)heldMs;
  return nullptr;
}
}  // namespace apps

void drawApp(const char* app) {
  if (!strcmp(app, "gmeter")) apps::gmeter();
  else if (!strcmp(app, "perf")) apps::perfApp();
  else if (!strcmp(app, "lap")) apps::lapApp();
  else if (!strcmp(app, "status")) apps::statusApp();
  else textC("Unknown app", CY, u8g2_font_helvB18_tr, col::CRIT);
}
