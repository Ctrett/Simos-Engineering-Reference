// GPS performance timer (0-60, 1/4 mile ...) and lap timer.
// All timing uses the GPS's own UTC fix time and interpolates between fixes.
#pragma once
#include "gps.h"

namespace perf {

enum Run { R_0_30MPH, R_0_60MPH, R_0_100KMH, R_60_130MPH, R_EIGHTH, R_QUARTER, R_COUNT };
extern const char* const NAMES[R_COUNT];

struct Result {
  bool have = false;
  float t = 0;        // seconds
  float trapKmh = 0;  // speed at the finish (distance runs)
};

enum class State { NoFix, NeedStop, Armed, Running, Done };

// called for every new result (name, seconds, trap speed km/h or 0)
extern void (*resultHook)(const char* name, float t, float trapKmh);

void begin();
void onFix(const gps::Fix& f);     // call once per new GPS fix
void clearBests();

State state();
float elapsed();                   // running time of the current standing-start run
Result last(Run r);
Result best(Run r);
bool newResult();                  // true once after a run produced a result

// ---- lap timer ----
bool setLine(const gps::Fix& f);   // start/finish at the current position & heading (needs > 10 km/h)
void clearLine();
bool hasLine();
int lapCount();                    // completed laps
bool lapRunning();
float lapCurrent();                // live time of the lap in progress
float lapLast();                   // NAN if none
float lapBestTime();               // NAN if none
float lapDelta();                  // live delta vs. best lap at the same distance, NAN if unknown

}  // namespace perf
