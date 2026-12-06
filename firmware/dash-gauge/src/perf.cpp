#include "perf.h"
#include <Preferences.h>
#include "config.h"

namespace perf {

void (*resultHook)(const char*, float, float) = nullptr;

const char* const NAMES[R_COUNT] = {"0-30 mph", "0-60 mph", "0-100 km/h", "60-130 mph", "1/8 mile", "1/4 mile"};

namespace {
constexpr float MPH = 1.609344f;
constexpr float SPEED_TARGET[R_COUNT] = {30 * MPH, 60 * MPH, 100, 0, 0, 0};
constexpr float DIST_TARGET[R_COUNT] = {0, 0, 0, 0, 201.168f, 402.336f};

Preferences prefs;
State gState = State::NoFix;
Result gLast[R_COUNT], gBest[R_COUNT];
bool gNew = false;

bool havePrev = false;
gps::Fix prev;
float stillFor = 0;
double tStart = 0;         // UTC tod of the run start
double tNow = 0;           // UTC tod of the latest fix
uint32_t msNow = 0;
float dist = 0, vMax = 0;

// rolling 60-130
bool rolling = false;
double rollStart = 0;

double since(double a, double b) {   // b - a with midnight wrap
  double d = b - a;
  if (d < -43200) d += 86400;
  return d;
}

void record(Run r, float t, float trap) {
  gLast[r].have = true;
  gLast[r].t = t;
  gLast[r].trapKmh = trap;
  gNew = true;
  if (!gBest[r].have || t < gBest[r].t) {
    gBest[r] = gLast[r];
    char k[8];
    snprintf(k, sizeof k, "b%d", r);
    prefs.putFloat(k, t);
    snprintf(k, sizeof k, "s%d", r);
    prefs.putFloat(k, trap);
  }
  Serial.printf("PERF %s: %.2f s\n", NAMES[r], t);
  if (resultHook) resultHook(NAMES[r], t, trap);
}

// ---- lap timer state ----
bool lineSet = false;
double lineLat = 0, lineLon = 0;
float lineHdg = 0, coslat = 1;
bool lapOn = false;
double lapStartTod = 0;
uint32_t lapStartMs = 0;
int laps = 0;
float lastLap = NAN, bestLap = NAN;
float lapDist = 0;
// distance -> time traces for the live delta (PSRAM)
constexpr int TRACE_N = 12000;     // 20 min at 10 Hz
float *curD = nullptr, *curT = nullptr, *bestD = nullptr, *bestT = nullptr;
int curN = 0, bestN = 0;
float gDelta = NAN;

void lineXY(const gps::Fix& f, float& along, float& across) {
  float dx = (f.lon - lineLon) * coslat * 111320.0f;
  float dy = (f.lat - lineLat) * 110540.0f;
  float h = lineHdg * DEG_TO_RAD;
  along = dx * sinf(h) + dy * cosf(h);
  across = dx * cosf(h) - dy * sinf(h);
}

void lapStep(const gps::Fix& f, float dt, float stepDist) {
  if (!lineSet) return;
  if (lapOn) {
    lapDist += stepDist;
    float t = since(lapStartTod, f.tod);
    if (curD && curN < TRACE_N) { curD[curN] = lapDist; curT[curN] = t; curN++; }
    // live delta against the best lap at the same distance
    gDelta = NAN;
    if (bestN > 1 && lapDist <= bestD[bestN - 1]) {
      int lo = 0, hi = bestN - 1;
      while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        if (bestD[mid] < lapDist) lo = mid; else hi = mid;
      }
      float span = bestD[hi] - bestD[lo];
      float k = span > 0 ? (lapDist - bestD[lo]) / span : 0;
      gDelta = t - (bestT[lo] + k * (bestT[hi] - bestT[lo]));
    }
  }
  float a0, c0, a1, c1;
  lineXY(prev, a0, c0);
  lineXY(f, a1, c1);
  if (!(a0 < 0 && a1 >= 0) || a1 - a0 <= 0) return;
  float k = -a0 / (a1 - a0);
  float across = c0 + k * (c1 - c0);
  if (fabsf(across) > LAP_LINE_HALF_WIDTH_M) return;
  double tCross = prev.tod + dt * k;
  if (lapOn) {
    float lap = since(lapStartTod, tCross);
    if (lap < LAP_MIN_S) return;
    laps++;
    lastLap = lap;
    if (isnan(bestLap) || lap < bestLap) {
      bestLap = lap;
      prefs.putFloat("lapBest", bestLap);
      if (curD) {
        memcpy(bestD, curD, curN * sizeof(float));
        memcpy(bestT, curT, curN * sizeof(float));
        bestN = curN;
      }
    }
    Serial.printf("LAP %d: %.2f s (best %.2f)\n", laps, lap, bestLap);
  }
  lapOn = true;
  lapStartTod = tCross;
  lapStartMs = f.ms - (uint32_t)((f.tod - tCross) * 1000);
  lapDist = 0;
  curN = 0;
  gDelta = 0;
}
}  // namespace

void begin() {
  prefs.begin("perf", false);
  for (int r = 0; r < R_COUNT; r++) {
    char k[8];
    snprintf(k, sizeof k, "b%d", r);
    float t = prefs.getFloat(k, NAN);
    if (!isnan(t)) {
      gBest[r].have = true;
      gBest[r].t = t;
      snprintf(k, sizeof k, "s%d", r);
      gBest[r].trapKmh = prefs.getFloat(k, 0);
    }
  }
  lineSet = prefs.getBool("line", false);
  lineLat = prefs.getDouble("lat", 0);
  lineLon = prefs.getDouble("lon", 0);
  lineHdg = prefs.getFloat("hdg", 0);
  bestLap = prefs.getFloat("lapBest", NAN);
  coslat = cosf(lineLat * DEG_TO_RAD);
  curD = (float*)ps_malloc(TRACE_N * sizeof(float));
  curT = (float*)ps_malloc(TRACE_N * sizeof(float));
  bestD = (float*)ps_malloc(TRACE_N * sizeof(float));
  bestT = (float*)ps_malloc(TRACE_N * sizeof(float));
  if (!curD || !curT || !bestD || !bestT) curD = nullptr;
}

void onFix(const gps::Fix& f) {
  bool good = f.valid && f.sats >= 4 && f.hdop < 5;
  if (!good) {
    havePrev = false;
    if (gState == State::Running) gState = State::Done;
    if (gState != State::Done) gState = State::NoFix;
    rolling = false;
    return;
  }
  if (!havePrev) {
    prev = f;
    havePrev = true;
    if (gState == State::NoFix) gState = State::NeedStop;
    return;
  }
  float dt = since(prev.tod, f.tod);
  if (dt <= 0 || dt > 1.5f) {      // gap in the data: start over
    prev = f;
    if (gState == State::Running) gState = State::Done;
    rolling = false;
    return;
  }
  float v0 = prev.speedKmh, v1 = f.speedKmh;
  float stepDist = (v0 + v1) / 2 / 3.6f * dt;
  tNow = f.tod;
  msNow = f.ms;

  // ---- standing start ----
  stillFor = v1 < 0.5f ? stillFor + dt : 0;
  switch (gState) {
    case State::NoFix:
    case State::NeedStop:
    case State::Done:
      if (stillFor >= 1.0f) gState = State::Armed;
      break;
    case State::Armed:
      if (v1 > PERF_LAUNCH_KMH && v1 > v0) {
        float a = (v1 - v0) / 3.6f / dt;                         // m/s^2 at launch
        double tc = prev.tod + dt * (PERF_LAUNCH_KMH - v0) / (v1 - v0);
        tStart = tc - (PERF_LAUNCH_KMH / 3.6f) / max(a, 0.5f);   // back to zero speed
        if (PERF_ROLLOUT_1FT) tStart += sqrtf(2 * 0.3048f / max(a, 0.5f));
        dist = 0.5f * (v1 / 3.6f) * since(tStart, f.tod);
        if (PERF_ROLLOUT_1FT) dist -= 0.3048f;
        vMax = v1;
        for (int r = 0; r < R_COUNT; r++) if (r != R_60_130MPH) gLast[r].have = false;
        gState = State::Running;
      }
      break;
    case State::Running: {
      float d0 = dist;
      dist += stepDist;
      vMax = max(vMax, v1);
      bool pending = false;
      for (int r = 0; r < R_COUNT; r++) {
        if (r == R_60_130MPH || gLast[r].have) continue;
        if (SPEED_TARGET[r] > 0) {
          if (v0 < SPEED_TARGET[r] && v1 >= SPEED_TARGET[r]) {
            double t = prev.tod + dt * (SPEED_TARGET[r] - v0) / (v1 - v0);
            record((Run)r, since(tStart, t), 0);
          } else pending = true;
        } else {
          if (d0 < DIST_TARGET[r] && dist >= DIST_TARGET[r]) {
            float k = (DIST_TARGET[r] - d0) / (dist - d0);
            record((Run)r, since(tStart, prev.tod + dt * k), v0 + k * (v1 - v0));
          } else pending = true;
        }
      }
      // lifted (speed fell well below the peak), stopped, or everything recorded
      if (!pending || v1 < vMax - 8 || v1 < 1) gState = State::Done;
      break;
    }
  }

  // ---- rolling 60-130 mph ----
  const float s60 = 60 * MPH, s130 = 130 * MPH;
  if (!rolling && v0 < s60 && v1 >= s60) {
    rolling = true;
    rollStart = prev.tod + dt * (s60 - v0) / (v1 - v0);
  } else if (rolling) {
    if (v1 < s60 - 8) rolling = false;
    else if (v0 < s130 && v1 >= s130) {
      record(R_60_130MPH, since(rollStart, prev.tod + dt * (s130 - v0) / (v1 - v0)), 0);
      rolling = false;
    }
  }

  lapStep(f, dt, stepDist);
  prev = f;
}

void clearBests() {
  for (int r = 0; r < R_COUNT; r++) gBest[r] = Result();
  prefs.clear();
  if (lineSet) {        // keep the lap line
    prefs.putBool("line", true);
    prefs.putDouble("lat", lineLat);
    prefs.putDouble("lon", lineLon);
    prefs.putFloat("hdg", lineHdg);
  }
  bestLap = NAN;
  bestN = 0;
}

State state() { return gState; }
float elapsed() {
  if (gState != State::Running) return 0;
  return since(tStart, tNow) + (millis() - msNow) / 1000.0f;
}
Result last(Run r) { return gLast[r]; }
Result best(Run r) { return gBest[r]; }
bool newResult() {
  bool n = gNew;
  gNew = false;
  return n;
}

bool setLine(const gps::Fix& f) {
  if (!f.valid || f.speedKmh < 10) return false;
  lineSet = true;
  lineLat = f.lat;
  lineLon = f.lon;
  lineHdg = f.course;
  coslat = cosf(lineLat * DEG_TO_RAD);
  prefs.putBool("line", true);
  prefs.putDouble("lat", lineLat);
  prefs.putDouble("lon", lineLon);
  prefs.putFloat("hdg", lineHdg);
  prefs.remove("lapBest");
  lapOn = true;               // we're on the line right now: start lap 1
  lapStartTod = f.tod;
  lapStartMs = f.ms;
  lapDist = 0;
  curN = 0;
  laps = 0;
  lastLap = bestLap = NAN;
  bestN = 0;
  gDelta = NAN;
  return true;
}
void clearLine() {
  lineSet = lapOn = false;
  prefs.putBool("line", false);
  laps = 0;
  lastLap = bestLap = NAN;
  bestN = 0;
}
bool hasLine() { return lineSet; }
int lapCount() { return laps; }
bool lapRunning() { return lapOn; }
float lapCurrent() { return lapOn ? (millis() - lapStartMs) / 1000.0f : 0; }
float lapLast() { return lastLap; }
float lapBestTime() { return bestLap; }
float lapDelta() { return lapOn ? gDelta : NAN; }

}  // namespace perf
