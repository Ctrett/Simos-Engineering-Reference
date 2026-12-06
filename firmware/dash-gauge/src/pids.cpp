#include "pids.h"

// Conversions derived from SimosTools PIDList22-USA.csv (which converts to US units).
static float rpm(float x) { return x / 4.0f; }                         // rpm
static float kpa10(float x) { return x / 10.0f; }                      // kPa
static float ambPress(float x) { return x / 120.6017666543982f; }      // kPa
static float afr(float x) { return x / 69.6598639456f; }               // AFR
static float afrSp(float x) { return x / 2229.11564626f; }             // AFR
static float deg100(float x) { return x / 100.0f; }                    // degrees
static float speedKmh(float x) { return x / 100.0f; }                  // km/h (= x/160.934 mph)
static float pedal(float x) { return x / 10.24f; }                     // %
static float minus40(float x) { return x - 40.0f; }                    // °C
static float oilC(float x) { return x / 10.0f - 273.15f; }             // °C (= x*0.18-459.652 °F)
static float iatC(float x) { return x * 0.75f - 48.0f; }               // °C (= x*1.35-54.4 °F)
static float gear(float x) { return x + 1.0f; }
static float batt(float x) { return x * 0.1015625f; }                  // V
static float turbo(float x) { return x / 163.84f; }                    // krpm
static float wastegate(float x) { return 100.0f - x / 100.0f; }        // %
static float torqueNm(float x) { return x / 10.0f; }                   // Nm (= x/7.37562 lbft)

Pid PIDS[P_COUNT] = {
  {0xF40C, 2, false, rpm,       "Engine Speed",   NAN, true},
  {0x39C0, 2, false, kpa10,     "MAP",            NAN, true},
  {0x39C1, 2, false, kpa10,     "MAP SP",         NAN, true},
  {0x13CA, 2, false, ambPress,  "Ambient Press",  NAN, true},
  {0x10C0, 2, false, afr,       "AFR",            NAN, true},
  {0xF444, 2, false, afrSp,     "AFR SP",         NAN, true},
  {0x2004, 2, true,  deg100,    "Ign Timing Avg", NAN, true},
  {0x2033, 2, false, speedKmh,  "Vehicle Speed",  NAN, true},
  {0x1070, 2, false, pedal,     "Pedal Pos",      NAN, true},
  {0xF405, 1, false, minus40,   "Coolant Temp",   NAN, true},
  {0x202F, 2, false, oilC,      "Oil Temp",       NAN, true},
  {0x1001, 1, false, iatC,      "IAT",            NAN, true},
  {0x200A, 2, true,  deg100,    "Knock Cyl 1",    NAN, true},
  {0x200B, 2, true,  deg100,    "Knock Cyl 2",    NAN, true},
  {0x200C, 2, true,  deg100,    "Knock Cyl 3",    NAN, true},
  {0x200D, 2, true,  deg100,    "Knock Cyl 4",    NAN, true},
  {0x210F, 2, false, gear,      "Current Gear",   NAN, true},
  {0x14A6, 1, false, batt,      "Battery Volts",  NAN, true},
  {0x1040, 2, false, turbo,     "Turbo Speed",    NAN, true},
  {0x39A2, 2, false, wastegate, "Wastegate",      NAN, true},
  {0x437C, 2, true,  torqueNm,  "Torque",         NAN, true},
};

// SimosTools sends at most 8 identifiers per 0x22 request.
const PidId FAST_GROUP[] = {P_RPM, P_MAP, P_MAP_SP, P_AFR, P_AFR_SP, P_IGN, P_SPEED, P_PEDAL};
const uint8_t FAST_GROUP_N = sizeof(FAST_GROUP) / sizeof(FAST_GROUP[0]);
const PidId SLOW_GROUP[] = {P_COOLANT, P_OIL, P_IAT, P_KNOCK1, P_KNOCK2, P_KNOCK3, P_KNOCK4, P_GEAR};
const uint8_t SLOW_GROUP_N = sizeof(SLOW_GROUP) / sizeof(SLOW_GROUP[0]);
const PidId EXTRA_GROUP[] = {P_AMB_PRESS, P_BATT, P_TURBO, P_WASTEGATE, P_TORQUE};
const uint8_t EXTRA_GROUP_N = sizeof(EXTRA_GROUP) / sizeof(EXTRA_GROUP[0]);

int findPidByDid(uint16_t did) {
  for (int i = 0; i < P_COUNT; i++)
    if (PIDS[i].did == did) return i;
  return -1;
}
