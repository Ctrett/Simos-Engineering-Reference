// Simos 18 UDS 0x22 identifiers, taken from SimosTools' PIDList22-USA.csv
// (github.com/Switchleg1/SimosTools, GPL-3.0). Values are converted to metric
// here; the M-Gauge frame builder converts them to MaxxECU scaling.
#pragma once
#include <Arduino.h>

enum PidId : uint8_t {
  P_RPM, P_MAP, P_MAP_SP, P_AMB_PRESS, P_AFR, P_AFR_SP, P_IGN, P_SPEED, P_PEDAL,
  P_COOLANT, P_OIL, P_IAT, P_KNOCK1, P_KNOCK2, P_KNOCK3, P_KNOCK4, P_GEAR,
  P_BATT, P_TURBO, P_WASTEGATE, P_TORQUE,
  P_COUNT
};

struct Pid {
  uint16_t did;
  uint8_t len;
  bool isSigned;
  float (*convert)(float raw);
  const char* name;
  float value;        // converted value, NAN until first reply
  bool enabled;       // cleared if the ECU rejects this identifier
};

extern Pid PIDS[P_COUNT];

// Request groups: the fast group is polled every other request.
extern const PidId FAST_GROUP[];
extern const uint8_t FAST_GROUP_N;
extern const PidId SLOW_GROUP[];
extern const uint8_t SLOW_GROUP_N;
extern const PidId EXTRA_GROUP[];
extern const uint8_t EXTRA_GROUP_N;

int findPidByDid(uint16_t did);
